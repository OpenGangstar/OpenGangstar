// OG-195 (cluster K27): the production RetailLevelObjectKindsHost, RetailWorldKindsHost (world_host_kinds.h).
//
// Synthetic: each K27 callee body against the ORIGINAL ARM code run under unicorn
// (tests/world_host_kinds_original.inc, port/build/reviews/OG-195/og195_oracle.py): Checkpoint::grabSceneNode's
// animator tail, Item::animate, Item::grabSceneNode's billboard placement, MenuManager::setTutorialIds /
// setRepairCost / getDepth, ScriptManager::getMission + Mission::failureCount, ScriptManager::message; the
// strict dependencies; the Player rows before step 9 (GetPlayer NULL).
// --assets: the retail Item glow models through setupItemSceneNode (the host's CGameBillboardFactory pools),
// placeItemBillboard and showItemBillboard over real billboards; every retail checkpoint / shop model through
// loopCheckpointAnimation over its DefaultFactory animator, and the same models from the session's CGameFactory
// (OG-246: the same constructScene(true) animator). The session rows (wantedLevel, minimap, Player, Shop objects) are checked over the loaded
// retail world in tests/world_session.cpp.
#include "world_host_kinds.h"

#include "filesystem.h"
#include "retail_actor_graph.h"
#include "retail_actor_resource.h"
#include "retail_actor_scene.h"
#include "retail_actor_scene_draw.h"
#include "retail_camera.h"
#include "retail_collada_animator.h"
#include "retail_material_renderer.h"
#include "retail_menu.h"
#include "retail_minimap.h"
#include "retail_mission_lifecycle.h"
#include "world_host_wanted.h"
#include "world_session.h"
#include "world_session_strict_hosts.h"

#include <cmath>
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <process.h>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OracleLine {
    const char *section;
    const char *line;
};
const OracleLine oracle[] = {
#include "world_host_kinds_original.inc"
};

int checks = 0;
void require(bool value, const std::string &what) {
    if (!value)
        throw std::runtime_error("FAILED: " + what);
    ++checks;
}
template <class F> bool rejects(F f) {
    try {
        f();
    } catch (const std::exception &) {
        return true;
    }
    return false;
}
std::vector<std::string> rows(const std::string &section) {
    std::vector<std::string> out;
    for (const auto &row : oracle)
        if (section == row.section)
            out.emplace_back(row.line);
    if (out.empty())
        throw std::runtime_error("no oracle section " + section);
    return out;
}
std::string row(const std::string &section, const std::string &prefix) {
    for (const auto &line : rows(section))
        if (line.rfind(prefix, 0) == 0)
            return line.substr(prefix.size());
    throw std::runtime_error("no oracle row " + section + ": " + prefix);
}
bool has(const std::string &section, const std::string &line) {
    for (const auto &l : rows(section))
        if (l == line)
            return true;
    return false;
}
std::string g(float v) {
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%.9g", static_cast<double>(v));
    return buffer;
}
std::string vec(const std::array<float, 3> &v) { return g(v[0]) + "," + g(v[1]) + "," + g(v[2]); }

// ---------------------------------------------------------------- fixtures
std::shared_ptr<RetailActorScene> nodeScene(const std::array<float, 3> &glowPosition = {},
                                            const std::array<float, 3> &glowScale = {1, 1, 1}) {
    auto source = std::make_shared<RetailActorSceneSource>();
    source->model.path = "./kinds.bdae";
    CityNode root{};
    root.name = "item-node";
    root.parent = -1;
    root.rotation = {0, 0, 0, 1};
    root.scale = {1, 1, 1};
    source->model.nodes.push_back(root);
    CityNode glow{};
    glow.name = "collectible_glow_dummy-node";
    glow.parent = 0;
    glow.translation = glowPosition;
    glow.rotation = {0, 0, 0, 1};
    glow.scale = glowScale;
    source->model.nodes.push_back(glow);
    source->model.visualScenes.push_back({"visual", "visual", 0, source->model.nodes.size()});
    return std::make_shared<RetailActorScene>(source);
}

// A RetailColladaAnimator whose clip 0 starts at `start` (and a second clip after it).
std::shared_ptr<RetailColladaAnimator> clipAnimator(std::int32_t start) {
    auto library = std::make_shared<CityAnimationLibrary>();
    library->path = "./kinds_anim.bdae";
    library->animationCount = 1;
    CityAnimationLibraryTrack track{0, "source", "item-node", CityAnimationTransform::translation, 1, 0, 1,
                                    {{start, {0, 0, 0, 0}}, {start + 300, {1, 2, 3, 0}}}};
    library->tracks.push_back(track);
    library->clips.push_back({"first", 100, {}, CityAnimationSource{0, start, start + 100}});
    library->clips.push_back({"second", 100, {}, CityAnimationSource{1, start + 150, start + 250}});
    return RetailColladaAnimator::create(library);
}

struct RecordingMissionHost final : RetailMissionHost {
    std::vector<std::int32_t> sounds;
    [[noreturn]] static void no(const char *m) { throw std::logic_error(std::string("mission host ") + m); }
    void clearInCutscene() override { no("clearInCutscene"); }
    void sampleAndSave() override { no("sampleAndSave"); }
    void setText(std::int32_t, std::int32_t) override { no("setText"); }
    void setTouchScreenInputs(bool) override { no("setTouchScreenInputs"); }
    void loadIntroSprite(const std::string &) override { no("loadIntroSprite"); }
    void setIntroAnimation(std::int32_t) override { no("setIntroAnimation"); }
    void restartIntroAnimation() override { no("restartIntroAnimation"); }
    std::int32_t introAnimation() override { no("introAnimation"); }
    bool introAnimationOver() override { no("introAnimationOver"); }
    void updateIntroAnimation(std::int32_t) override { no("updateIntroAnimation"); }
    void drawIntroAnimation() override { no("drawIntroAnimation"); }
    void soundStop(std::int32_t) override { no("soundStop"); }
    void playPriorityAudio(std::int32_t) override { no("playPriorityAudio"); }
    void playSound(std::int32_t sound, bool loop) override {
        require(!loop, "Mission::message plays its sound once");
        sounds.push_back(sound);
    }
    bool hudVisible() override { no("hudVisible"); }
    void hideHud() override { no("hideHud"); }
    void showHud() override { no("showHud"); }
    void resetWantedLevel() override { no("resetWantedLevel"); }
    bool screenPressed() override { no("screenPressed"); }
    bool blockingCommandsSkipped() override { no("blockingCommandsSkipped"); }
    bool inCinematic() override { no("inCinematic"); }
    void unloadAllSounds() override { no("unloadAllSounds"); }
    void clearPhotoTargets() override { no("clearPhotoTargets"); }
    void addCash(std::int32_t, std::int32_t) override { no("addCash"); }
    void recordMissionCash(std::int32_t) override { no("recordMissionCash"); }
    void recordMissionEnded() override { no("recordMissionEnded"); }
    std::int32_t ambientSound() override { no("ambientSound"); }
    bool evaluateCondition(std::int32_t, std::int32_t) override { no("evaluateCondition"); }
    std::int32_t conditionCause(std::int32_t) override { no("conditionCause"); }
    void drawCondition(std::int32_t) override { no("drawCondition"); }
    void deleteCondition(std::int32_t) override { no("deleteCondition"); }
    std::array<std::int32_t, 2> screenDimensions() override { no("screenDimensions"); }
    void drawRectangle(std::uint8_t, std::int32_t, std::int32_t) override { no("drawRectangle"); }
};

// The session owners of the unit fixture: a ScriptManager / Mission / WantedLevelManager stand-in with
// settable words, no Player (GetPlayer NULL, before step 9) and no AchievementManager.
struct TestSession final : RetailWorldKindsSession {
    bool cinematic = false, armed = true;
    std::int32_t wanted = 0;
    RetailMissionTextState text;
    std::unique_ptr<RetailMission> missionObject;
    RecordingMissionHost missionHostObject;
    bool inCinematic() override { return cinematic; }
    bool scriptTutorialsArmed() override { return armed; }
    RetailMission *mission() override { return missionObject.get(); }
    RetailMissionHost &missionHost() override { return missionHostObject; }
    std::int32_t wantedLevel() override { return wanted; }
    RetailPlayerObject *player() override { return nullptr; }
    RetailWorldAchievements &achievements() override {
        throw std::logic_error("AchievementManager (K13) is not part of the unit fixture");
    }
    RetailWantedLevelManager &wantedManager() override {
        throw std::logic_error("WantedLevelManager (K32) is not part of the unit fixture");
    }
    void processWantedLevel() override { throw std::logic_error("_processWantedLevel (K32) is not part of the unit fixture"); }
    RetailWeaponManager *weaponManager() override { return nullptr; } // before step 9
    RetailWorldHud &hud() override { throw std::logic_error("CHudManager (K11) is not part of the unit fixture"); }
    RetailWorldSound &sound() override { throw std::logic_error("SoundManager (K12) is not part of the unit fixture"); }
};

struct TestMenuHost final : StrictMenuHost {
    std::vector<std::string> stack;
    std::vector<std::int32_t> sounds;
    std::int32_t depth() override { return static_cast<std::int32_t>(stack.size()); }
    void pushState(const char *name) override { stack.emplace_back(name); }
    void popState() override { stack.pop_back(); }
    std::string currentStateName() override { return stack.empty() ? std::string() : stack.back(); }
    void refreshCurrentState() override {}
    void playSound(std::int32_t id) override { sounds.push_back(id); }
};

struct RecordingTutorial final : RetailWorldWantedTutorial {
    std::vector<std::array<std::int32_t, 2>> ids;
    void setTutorialIds(std::int32_t a, std::int32_t b) override { ids.push_back({a, b}); }
    void pushBlockingTutorial() override { throw std::logic_error("GSBlockingTutorial is not a K27 callee"); }
};
struct StrictSeats final : RetailSpawnSeatVehicles {
    RetailVehicle &vehicle(RetailCharacterVehicle &) override { retailWorldSessionReach("K20", "seat vehicle (K27)"); }
};
struct RecordingMenus final : RetailWorldKindsMenus {
    std::vector<std::string> pushed;
    void pushCarRentalMenu() override { pushed.push_back("pushCarRentalMenu"); }
    void pushWeaponShopMenu() override { pushed.push_back("pushWeaponShopMenu"); }
    void pushCarRepairMenu() override { pushed.push_back("pushCarRepairMenu"); }
};

RetailSprite minimapSprite() {
    RetailSprite sprite;
    sprite.modules.push_back({0, 0, 0, 64, 64});
    sprite.parts.push_back({0, 0, 0, 0, 0});
    for (int i = 0; i < 23; ++i)
        sprite.frames.push_back({0, 1, "", {}});
    return sprite;
}

struct Clock final : RetailScenePoolTimer {
    std::uint32_t now = 0;
    std::uint32_t getRealTime() override { return now += 10; }
};
struct NoFactory final : RetailLevelObjectFactory {
    std::shared_ptr<RetailActorScene> constructScene(const std::string &name) override {
        throw std::logic_error("constructScene(" + name + ") is not reached by the K27 fixture");
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &, const std::string &) override {
        throw std::logic_error("constructNode is not reached by the K27 fixture");
    }
};
struct NoLock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override { throw std::logic_error("Lock::setTarget"); }
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Targets final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    NoLock lockOwner;
    RetailCharacterTarget &player() override { throw std::logic_error("GetPlayer target"); }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override { throw std::logic_error("removeChild"); }
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override { throw std::logic_error("preflightDestroy"); }
    void destroy(RetailGameObjectListEntity &) noexcept override { std::terminate(); }
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override { throw std::logic_error("createFromMetatype"); }
};

// The kinds rig: a level world (pools over the device clock), the host over the test session and the
// application owners, one Item.
struct Rig {
    ResourceFileSystem files;
    RetailColladaAnimatorDatabase animators{files};
    RetailActorGraph graph;
    Clock clock;
    RetailScenePoolManager pools{graph, clock};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Targets targets;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, targets, targets};
    NoFactory gameFactory;
    RetailLevelObjectKindsGlobals globals;
    TestSession session;
    RetailCameraManager camera;
    RetailSprite sprite = minimapSprite();
    RetailTargetMarker marker;
    RetailMiniMap map{sprite, marker};
    TestMenuHost menuHost;
    RetailMenuManager menu{menuHost};
    RecordingTutorial tutorial;
    StrictSeats seats;
    RecordingMenus menus;
    RetailWorldKindsHost host{
        RetailWorldKindsOwners{session, files, animators, tables, pools, camera, map, menu, tutorial, seats, menus}};
    RetailLevelObjectKindsWorld kinds{level, gameFactory, globals, host};
    std::shared_ptr<RetailItem> item = std::make_shared<RetailItem>(kinds);
    explicit Rig(const std::filesystem::path &directory) : files(directory) { tables.setup(); }
};

// ---------------------------------------------------------------- synthetic
void checkpointRows(Rig &rig) {
    for (int count : {0, 1, 2}) {
        const auto section = "checkpointGrab animators=" + std::to_string(count);
        auto scene = nodeScene();
        std::vector<std::shared_ptr<RetailColladaAnimator>> list;
        for (int i = 0; i < count; ++i) {
            list.push_back(clipAnimator(100 * (i + 1)));
            list.back()->timeline()->setClip(1);
            list.back()->timeline()->setLoop(false);
            scene->root().addAnimator(list.back());
        }
        rig.host.loopCheckpointAnimation(*scene);
        for (int i = 0; i < count; ++i) {
            const auto &tl = *list[i]->timeline();
            const auto prefix = "animator" + std::to_string(i) + " ";
            const bool clip = has(section, prefix + "setClip 0"), loop = has(section, prefix + "setLoop 1");
            require(clip == (tl.currentClipIndex() == 0) && loop == tl.getLoop() &&
                        (!clip || tl.timeMs() == tl.clipStart(0)),
                    "Checkpoint::grabSceneNode " + section + ": animator " + std::to_string(i) + " setClip / setLoop");
        }
        // The original's empty-list branch makes no animator call (rows: getAnimators only).
        require(count != 0 || rows(section).size() == 3, "checkpointGrab animators=0: no animator call");
    }
    // An animator without a timeline controller: setAnimationClip dereferences +8 (NULL).
    auto detached = nodeScene();
    auto animator = clipAnimator(0);
    animator->setTimeline({});
    detached->root().addAnimator(animator);
    require(rejects([&] { rig.host.loopCheckpointAnimation(*detached); }),
            "loopCheckpointAnimation over a detached first animator dereferences NULL");
    std::cout << "loopCheckpointAnimation: Checkpoint::grabSceneNode 0x2f763d rows checked\n";
}

void animateRows(Rig &rig) {
    struct Case {
        int count;
        bool controller;
        std::int32_t start;
    };
    // The host is Item::animate(true, true, true) over the Item's own scene (start = node = loop = 1).
    for (const Case c : {Case{1, true, 1200}, Case{0, true, 5}, Case{1, false, 5}, Case{2, true, 77}}) {
        const auto section = "animate start=1 node=1 animators=" + std::to_string(c.count) +
                             " controller=" + std::to_string(c.controller ? 1 : 0) + " loop=1 startTime=" +
                             std::to_string(c.start);
        auto scene = nodeScene();
        std::vector<std::shared_ptr<RetailColladaAnimator>> list;
        for (int i = 0; i < c.count; ++i) {
            list.push_back(clipAnimator(i == 0 ? c.start : c.start + 1000));
            list.back()->timeline()->jumpTo(list.back()->timeline()->startTime() + 40);
            list.back()->timeline()->setLoop(false);
            if (!c.controller)
                list.back()->setTimeline({});
            scene->root().addAnimator(list.back());
        }
        rig.host.animateItem(*rig.item, *scene);
        for (int i = 0; i < c.count; ++i) {
            const auto *tl = list[i]->timeline().get();
            const auto prefix = "animator" + std::to_string(i) + " ";
            if (!tl) {
                require(!has(section, prefix + "setLoop 1"), section + ": no controller, no call");
                continue;
            }
            const bool loop = has(section, prefix + "setLoop 1");
            const bool jump = has(section, prefix + "jumpTo " + std::to_string(tl->startTime()));
            require(loop == tl->getLoop() && jump == (tl->timeMs() == tl->startTime()),
                    "Item::animate " + section + ": animator " + std::to_string(i));
        }
    }
    std::cout << "animateItem: Item::animate 0x2fcb9d rows checked\n";
}

void placeRows(Rig &rig) {
    struct Case {
        std::array<float, 3> root, glow, scale;
        int pool;
    };
    const Case cases[] = {{{1.0f, 2.0f, 3.0f}, {0.5f, -0.25f, 7.0f}, {2.0f, 2.0f, 2.0f}, 3},
                          {{100.125f, -2048.5f, 12.75f}, {0.1f, 0.2f, 0.3f}, {1.5f, 0.75f, 1.0f}, 0},
                          {{-3.5e3f, 1e-3f, 0.0f}, {-0.0f, 4.5f, -9.25f}, {0.001f, 1000.0f, 3.0f}, 12}};
    int index = 0;
    for (const auto &c : cases) {
        // The oracle names the case by its index (its header prints the generator's decimal inputs).
        const auto prefix = "itemGrab " + std::to_string(index++) + " ";
        std::string section;
        for (const auto &r : oracle)
            if (std::string(r.section).rfind(prefix, 0) == 0)
                section = r.section;
        require(section.find(" pool=" + std::to_string(c.pool)) != std::string::npos, prefix + "oracle case");
        auto main = nodeScene(c.glow, c.scale);
        main->root().setPosition(c.root); // Transformation::grabSceneNode's setPosition
        auto billboard = nodeScene();
        const auto *glow = main->root().findUid("collectible_glow_dummy-node");
        rig.host.placeItemBillboard(*rig.item, *billboard, glow, *main);
        auto &node = billboard->root();
        require(has(section, "billboard setScale " + vec(node.scale())) &&
                    has(section, "billboard setPosition " + vec(node.position())) &&
                    has(section, "billboard updateAbsolutePosition 0"),
                "Item::grabSceneNode " + section + ": billboard scale / position (" + vec(node.scale()) + " / " +
                    vec(node.position()) + ")");
        const auto &m = node.absolute();
        require(m[12] == node.position()[0] && m[13] == node.position()[1] && m[14] == node.position()[2],
                section + ": updateAbsolutePosition(false) of the parentless billboard");
    }
    auto main = nodeScene();
    auto billboard = nodeScene();
    require(rejects([&] { rig.host.placeItemBillboard(*rig.item, *billboard, nullptr, *main); }),
            "placeItemBillboard with the NULL badge lookup dereferences it");
    std::cout << "placeItemBillboard: Item::grabSceneNode 0x2fcc2c..0x2fcca4 rows checked\n";
}

void menuScriptRows(Rig &rig) {
    for (const auto &[a, b] : {std::array<std::int32_t, 2>{0x3080, 0x3081}, {-1, 7}}) {
        rig.host.setTutorialIds(a, b);
        const auto got = rig.tutorial.ids.back();
        require(row("setTutorialIds", std::to_string(a) + " " + std::to_string(b) + " -> ") ==
                    "+0x48 " + std::to_string(got[0]) + " +0x4c " + std::to_string(got[1]),
                "MenuManager::setTutorialIds 0x2e3e8d forwarded to the tutorial owner");
    }
    for (std::int32_t cost : {0, 1234, -1}) {
        rig.host.setRepairCost(cost);
        require(row("setRepairCost", std::to_string(cost) + " -> ") == "+0x50 " + std::to_string(rig.menu.repairCost),
                "MenuManager::setRepairCost 0x2e3eb5: RetailMenuManager::repairCost");
    }
    for (std::int32_t depth : {0, 1, 3}) {
        rig.menuHost.stack.assign(static_cast<std::size_t>(depth), "State");
        require(row("getDepth", "menufx depth=" + std::to_string(depth) + " -> ") == std::to_string(rig.host.menuDepth()),
                "MenuManager::getDepth 0x2e465d");
    }
    // popAll(false) / push("Tutorial", true): the RetailMenuManager bodies (0x2e6461 / 0x2e64bd).
    rig.menuHost.stack = {"A", "B"};
    rig.menuHost.sounds.clear();
    rig.host.menuPopAll();
    require(rig.menuHost.stack.empty() && rig.menuHost.sounds == std::vector<std::int32_t>{0xda},
            "menuPopAll: MenuManager::popAll(false) pops every state and plays 0xda");
    rig.host.menuPushTutorial();
    require(rig.menuHost.stack == std::vector<std::string>{"Tutorial"} && rig.menuHost.sounds.size() == 1,
            "menuPushTutorial: MenuManager::push(\"Tutorial\", true) is silent");
    // ScriptManager::getMission 0x33d08d + Mission::failureCount 0x335ca5.
    require(rejects([&] { rig.host.missionFailureCount(); }), "missionFailureCount before loadMissions (NULL Mission)");
    rig.session.missionObject = std::make_unique<RetailMission>(rig.session.text);
    for (std::int32_t failures : {0, 2, 9}) {
        rig.session.missionObject->setFailureCount(failures);
        require(row("missionFailureCount", "failures=" + std::to_string(failures) + " -> ") ==
                    "mission 1 count " + std::to_string(rig.host.missionFailureCount()),
                "missionFailureCount");
    }
    // ScriptManager::message 0x33e8c1: no Mission -> no call; a Mission -> Mission::message(id).
    auto loaded = std::move(rig.session.missionObject);
    for (const bool mission : {false, true}) {
        for (const std::int32_t id : {0x302d, 0x302c}) {
            char section[64];
            std::snprintf(section, sizeof section, "message mission=%d id=%#x", mission ? 1 : 0, id);
            rig.session.missionObject.reset();
            if (mission)
                rig.session.missionObject = std::make_unique<RetailMission>(rig.session.text);
            rig.session.text = {};
            rig.session.missionHostObject.sounds.clear();
            rig.host.scriptMessage(id);
            const bool called = rig.session.text.hudRequests == 1;
            require(called == (row(section, "= calls ") == "1") &&
                        (!called || (rig.session.text.currentMessage == id &&
                                     rig.session.missionHostObject.sounds == std::vector<std::int32_t>{224})),
                    std::string("ScriptManager::message ") + section);
        }
    }
    rig.session.missionObject = std::move(loaded);
    rig.session.cinematic = true;
    rig.session.armed = true;
    require(rig.host.inCinematic() && rig.host.tutorialsEnabled(), "isInCinematic / ScriptManager +0x4e");
    rig.session.wanted = 3;
    require(rig.host.wantedLevel() == 3, "WantedLevelManager +8");
    rig.camera.node.position = {1.5f, -2.0f, 30.25f};
    require(rig.host.cameraPosition() == rig.camera.node.position, "CameraManager camera vt+0xb0 getPosition");
    require(rig.host.minimap() == &rig.map, "CHudManager +0x88 MiniMap");
    std::cout << "menu / script / mission rows checked\n";
}

void dependencyRows(Rig &rig) {
    // Shop::trigger's StateMachine pushes are the K42 dependency, in the order Shop::trigger reaches them.
    rig.host.pushCarRentalMenu();
    rig.host.pushWeaponShopMenu();
    rig.host.pushCarRepairMenu();
    require(rig.menus.pushed ==
                std::vector<std::string>{"pushCarRentalMenu", "pushWeaponShopMenu", "pushCarRepairMenu"},
            "the StateMachine shop menus are the K42 dependency's");
    // Every Player row before step 9: PlayerTest::GetPlayer is NULL (the original dereferences it).
    RetailShopObject shop(rig.kinds);
    require(rejects([&] { rig.host.playerClosestShopIs(shop); }) && rejects([&] { rig.host.setClosestShop(shop); }) &&
                rejects([&] { rig.host.playerPosition(); }) && rejects([&] { rig.host.playerFlags(); }) &&
                rejects([&] { rig.host.playerDriving(); }) && rejects([&] { rig.host.playerHasVehicle(); }) &&
                rejects([&] { rig.host.vehiclePosition(); }) && rejects([&] { rig.host.vehicleHealth(); }) &&
                rejects([&] { rig.host.vehicleMaxHealth(); }) && rejects([&] { rig.host.vehicleRepairPrice(); }) &&
                rejects([&] { rig.host.richAsCroesus(); }) && rejects([&] { rig.host.playerCash(); }),
            "every PlayerTest row refuses a NULL GetPlayer");
    require(rejects([&] { rig.host.recordShopCarRental(0); }), "recordShopCarRental reaches the K13 part");
    // A billboard that the host's CGameBillboardFactory did not build has no CustomBillboardSceneNode state.
    auto billboard = nodeScene();
    require(rejects([&] { rig.host.showItemBillboard(*rig.item, *billboard); }),
            "showItemBillboard of a scene that is not a CGameBillboardFactory construction");
    std::cout << "dependency rows checked\n";
}

void synthetic() {
    const auto directory = std::filesystem::temp_directory_path() / ("og195-kinds-empty-" + std::to_string(_getpid()));
    std::filesystem::create_directories(directory);
    {
        Rig rig(directory);
        checkpointRows(rig);
        animateRows(rig);
        placeRows(rig);
        menuScriptRows(rig);
        dependencyRows(rig);
    }
    std::filesystem::remove_all(directory);
}

// ---------------------------------------------------------------- retail
std::vector<std::string> modelsWith(const std::filesystem::path &directory, const std::vector<std::string> &needles) {
    std::vector<std::string> out;
    for (const auto &entry : std::filesystem::directory_iterator(directory)) {
        if (entry.path().extension() != ".bdae")
            continue;
        std::ifstream in(entry.path(), std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        for (const auto &needle : needles)
            if (bytes.find(needle + '\0') != std::string::npos) {
                out.push_back(entry.path().filename().string());
                break;
            }
    }
    return out;
}

void assets(const std::filesystem::path &directory) {
    Rig rig(directory);
    // Item::setupSceneNode over every retail model with an Item glow dummy, then the Item::grabSceneNode
    // billboard placement and Item::show over a billboard of the pool it created.
    const auto glowModels = modelsWith(directory, {"collectible_glow_dummy-node", "badge_glow_dummy-node"});
    require(!glowModels.empty(), "retail models with an Item glow dummy");
    rig.tables.minimum[rig.item->cachedMetatype()] = 2;
    std::size_t placed = 0;
    std::set<int> shownPools;
    RetailActorBillboardCamera view;
    rig.host.billboardFactory().setCamera([&] { return view; });
    RetailMaterialRendererRegistry registry;
    retailCreateMaterialRenderers(registry);
    for (const auto &model : glowModels) {
        auto main = std::make_shared<RetailActorScene>(RetailActorLoadedResource::load(rig.files, "./" + model));
        void *parameters[2] = {};
        rig.host.setupItemSceneNode(*rig.item, 0, *main, 2, parameters);
        const bool collectible = main->root().findUid("collectible_glow_dummy-node") != nullptr;
        const auto pool = static_cast<int>(reinterpret_cast<std::intptr_t>(parameters[1]));
        const auto &poolState = rig.pools.pool(static_cast<std::size_t>(pool));
        require(parameters[0] && poolState.factory() == &rig.host.billboardFactory() &&
                    poolState.name() == (collectible ? "./collectible_glow.bdae" : "./badge_glow.bdae") &&
                    poolState.size() >= (collectible ? 4u : 2u),
                model + ": Item::setupSceneNode glow pool of the host's CGameBillboardFactory");
        auto *billboard = rig.pools.grab(pool, nullptr, 0, nullptr);
        // A fresh CustomBillboardSceneNode is hidden (its setParent(NULL)); Item::show's setVisible(true) stays
        // on the node after the drop, so only a pool's first grab is checked hidden.
        require(billboard && (!shownPools.insert(pool).second || !billboard->root().locallyVisible()),
                model + ": a hidden pooled billboard");
        main->root().setPosition({10.0f, -20.0f, 5.5f});
        const auto *glow = static_cast<const RetailActorSceneNode *>(parameters[0]);
        rig.host.placeItemBillboard(*rig.item, *billboard, glow, *main);
        const auto &p = billboard->root().position();
        require(billboard->root().scale() == glow->scale() && p[0] == 10.0f + glow->position()[0] &&
                    p[1] == -20.0f + glow->position()[1] && p[2] == 5.5f + glow->position()[2],
                model + ": the billboard at the glow dummy");
        rig.host.showItemBillboard(*rig.item, *billboard);
        require(billboard->root().locallyVisible() && rig.host.billboardFactory().billboard(*billboard).visible(),
                model + ": Item::show's billboard setVisible(true)");
        // OG-754: the glow's material culls back faces, so its front has to face the camera, wherever that stands.
        for (int k = 0; k < 8; ++k) {
            const float angle = 0.3f + 0.785398f * float(k);
            view.target = {p[0], p[1], p[2]};
            view.position = {p[0] + 500.f * std::cos(angle), p[1] + 500.f * std::sin(angle), p[2] + 80.f};
            billboard->root().onAnimate(16u * unsigned(k));
            const auto list = retailActorSceneDrawList(*billboard, nullptr, registry, std::nullopt);
            require(!list.surfaces.empty(), model + ": the glow draws");
            for (const auto &surface : list.surfaces) {
                require(surface.material && surface.material->cullsBackFaces(), model + ": the glow's material culls back faces");
                for (auto i = surface.firstIndex; i < surface.firstIndex + surface.indexCount; i += 3) {
                    const auto &a = list.vertices.at(list.indices.at(i)).position, &b = list.vertices.at(list.indices.at(i + 1)).position,
                               &c = list.vertices.at(list.indices.at(i + 2)).position;
                    const float u[3]{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3]{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
                    const float n[3]{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
                    const float toward = n[0] * std::cos(angle) + n[1] * std::sin(angle);
                    require(toward > 0.99f * std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), model + ": the glow faces the camera");
                }
            }
        }
        rig.pools.drop(pool, billboard);
        ++placed;
    }
    std::cout << placed << " retail Item glow models through setupItemSceneNode / placeItemBillboard / "
              << "showItemBillboard\n";
    // Checkpoint::grabSceneNode's animator tail over every retail checkpoint / shop model with its DefaultFactory
    // animator (constructScene(true)'s tail), and the same models from the CGameFactory (OG-246: it runs the
    // same tail, so the root carries the same animator count).
    std::size_t looped = 0, empty = 0;
    RetailColladaSceneFactory gameFactory(rig.files, rig.animators, RetailColladaSceneFactory::Kind::gameFactory);
    for (const auto &entry : std::filesystem::directory_iterator(directory)) {
        const auto name = entry.path().filename().string();
        if (entry.path().extension() != ".bdae" || (name.rfind("checkpoint", 0) != 0 && name.rfind("shop", 0) != 0))
            continue;
        auto scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::load(rig.files, "./" + name));
        auto animator = rig.animators.attachSceneAnimator(*scene, "./" + name);
        if (animator) {
            animator->timeline()->setLoop(false);
            rig.host.loopCheckpointAnimation(*scene);
            require(animator->timeline()->getLoop() && animator->timeline()->currentClipIndex() == 0,
                    name + ": setAnimationClip(0) and setLoop(true) on the first animator");
            ++looped;
        } else {
            rig.host.loopCheckpointAnimation(*scene); // the original's empty-list branch
            ++empty;
        }
        auto built = gameFactory.constructScene("./" + name);
        require(built->root().animatorCount() == (animator ? 1u : 0u),
                name + ": the CGameFactory construction carries constructScene(true)'s animator (OG-246)");
        if (animator) {
            auto *timeline = retailFirstAnimatorTimeline(built->root());
            require(timeline != nullptr, name + ": the CGameFactory root animator's controller");
            timeline->setLoop(false);
        }
        rig.host.loopCheckpointAnimation(*built);
        if (animator) {
            const auto *timeline = retailFirstAnimatorTimeline(built->root());
            require(timeline->getLoop() && timeline->currentClipIndex() == 0,
                    name + ": CGameFactory setAnimationClip(0) and setLoop(true) on the first animator");
        }
    }
    require(looped > 0, "retail checkpoint models with an animator");
    std::cout << looped << " retail checkpoint / shop models looped, " << empty << " without an animator\n";
}
} // namespace

int main(int argc, char **argv) {
    try {
        std::string assetsDir;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--assets" && i + 1 < argc)
                assetsDir = argv[++i];
            else
                throw std::invalid_argument("usage: world_host_kinds_test [--assets <dir>]");
        }
        synthetic();
        if (!assetsDir.empty())
            assets(assetsDir);
        std::cout << "world_host_kinds: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "world_host_kinds_test: " << error.what() << '\n';
        return 1;
    }
}
