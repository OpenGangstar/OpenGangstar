// OG-306: the LevelObject words WaitKilled (87, Script::executeCommand 0x33a526) writes on the production
// mission car (RetailMissionCarMarks), and the production LevelObject::loadHighlights 0x316a85 tables.
//
// Original evidence (llvm-objdump --mcpu=arm1136jf-s, libsanangeles.so):
//  * WaitKilled not done 0x33bfb8..0x33bfe8: showHighlight(+0x44 target, 0) 0x316d09, displayOnMinimap(target,
//    1, 1) 0x33e975, setScriptObjectAction 2 / 4, return 0. Done 0x33a568..0x33a598: showHighlight(target, -1),
//    displayOnMinimap(target, 0, 1), unsetScriptObjectAction 2 / 4, return 1. No Vehicle::tagForKill call.
//  * showHighlight 0x316d08..0x316d38: icon < 0 -> 0x316dce; ldr +0x14; s_highlightsIcons[icon] stored to
//    +0x2c (0x316d22); s_highlights[icon] read (0x316d2a); +0x14 != 0 returns; +0x10 == 0 returns.
//  * displayOnMinimap 0x33e974..0x33e9bc: shown: +4 & 0x20 returns; MiniMap (Application +0x4c -> +0x88)
//    registerForMapTracking; +4 |= 0x20. hidden: +4 &= ~0x20; deregisterForMapTracking.
//  * registerForMapTracking 0x329688 / deregisterForMapTracking 0x3296fa..0x329700 read +0x2c; -1 is skipped.
//  * ./Highlights.array (retail): 2 highlights "./target_thug.bdae", "./target_car.bdae"; icons 50, 46.
#include "retail_mission_car_marks.h"

#include "filesystem.h"
#include "retail_actor_graph.h"
#include "retail_collada_animator.h"
#include "retail_mission.h"
#include "retail_scene_pool.h"
#include "retail_script_vm.h"
#include "world_session.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool ok, const std::string &what) {
    if (!ok)
        throw std::runtime_error("check failed: " + what);
}

template <class F> std::string thrown(F &&f) {
    try {
        f();
    } catch (const std::exception &e) {
        return e.what();
    }
    return {};
}

RetailLevelObjectHighlights tables() {
    RetailLevelObjectHighlights t;
    t.pools = {3, 4};
    t.icons = {50, 46};
    t.loaded = true;
    return t;
}

void showHighlight() {
    RetailMissionCarMarks marks;
    const RetailLevelObjectHighlights unloaded;
    require(thrown([&] { retailMissionCarShowHighlight(marks, unloaded, 0, true); }).find("0x316d1e") !=
                    std::string::npos &&
                marks.icon == -1 && !marks.highlight,
            "s_highlights NULL before loadHighlights: throws before the +44 store");
    const auto t = tables();
    require(thrown([&] { retailMissionCarShowHighlight(marks, t, 2, true); }).find("0x316d20") != std::string::npos &&
                marks.icon == -1,
            "an index past the tables throws");
    // Without a scene node: +44 is stored first, nothing is held.
    retailMissionCarShowHighlight(marks, t, 1, false);
    require(marks.icon == 46 && !marks.highlight, "no +16: +44 = s_highlightsIcons[1], returns");
    retailMissionCarShowHighlight(marks, t, 0, true);
    require(marks.icon == 50 && marks.highlight, "icon 0: +44 = 50, +20 held");
    // Held: the +44 store still runs, the held node stays.
    retailMissionCarShowHighlight(marks, t, 1, true);
    require(marks.icon == 46 && marks.highlight, "+20 held: +44 rewritten, nothing more");
    retailMissionCarShowHighlight(marks, t, -1, true);
    require(marks.icon == 46 && !marks.highlight, "icon -1: +20 released, +44 kept");
    retailMissionCarShowHighlight(marks, t, -1, true);
    require(marks.icon == 46 && !marks.highlight, "icon -1 without +20: nothing");
}

void displayOnMinimap() {
    RetailMissionCarMarks marks;
    // +44 == -1: the bit is set, the MiniMap does not list it; a later +44 does not register it either.
    retailMissionCarDisplayOnMinimap(marks, true, true);
    require(marks.flags == 0x20u && !marks.tracked, "+44 -1: +4 |= 0x20, not listed");
    marks.icon = 50;
    retailMissionCarDisplayOnMinimap(marks, true, true);
    require(marks.flags == 0x20u && !marks.tracked, "+4 bit 0x20 set: returns before registerForMapTracking");
    retailMissionCarDisplayOnMinimap(marks, true, false);
    require(marks.flags == 0 && !marks.tracked, "hidden: +4 &= ~0x20");
    retailMissionCarDisplayOnMinimap(marks, true, true);
    require(marks.flags == 0x20u && marks.tracked, "+44 50: listed, +4 |= 0x20");
    retailMissionCarDisplayOnMinimap(marks, true, true);
    require(marks.flags == 0x20u && marks.tracked, "shown again: unchanged");
    retailMissionCarDisplayOnMinimap(marks, true, false);
    require(marks.flags == 0 && !marks.tracked, "hidden: deregistered");
    // Without a MiniMap (CHudManager +0x88 NULL) only the bit changes.
    retailMissionCarDisplayOnMinimap(marks, false, true);
    require(marks.flags == 0x20u && !marks.tracked, "no MiniMap: bit only");
    marks.tracked = true;
    retailMissionCarDisplayOnMinimap(marks, false, false);
    require(marks.flags == 0 && marks.tracked, "no MiniMap: hide leaves the registry");
    // A hide with +44 == -1 does not deregister (0x3296fe).
    marks = {};
    marks.tracked = true;
    retailMissionCarDisplayOnMinimap(marks, true, false);
    require(marks.tracked, "+44 -1: deregisterForMapTracking removes nothing");
}

std::vector<uint8_t> word(int32_t value) {
    const auto bits = static_cast<uint32_t>(value);
    return {static_cast<uint8_t>(bits >> 24), static_cast<uint8_t>(bits >> 16), static_cast<uint8_t>(bits >> 8),
            static_cast<uint8_t>(bits)};
}

std::vector<uint8_t> text(std::string_view value) {
    auto bytes = word(static_cast<int32_t>(value.size()));
    bytes.insert(bytes.end(), value.begin(), value.end());
    return bytes;
}

// WaitKilled on a Vehicle through the mission adapter, bound as production binds the Script 36 pickup:
// markLockTarget(true) / clearKilledTarget run showHighlight then displayOnMinimap on the car's marks.
void waitKilledVehicle() {
    const auto pickup = text("aPickup_00");
    RetailScriptExecution scripts({{{87, pickup}, {57, word(0)}}});
    RetailScriptObjectIndex objects;
    objects.category.fill(-1);
    objects.category[0] = 3; // a Vehicle (0x33a540 category 3)
    RetailScriptObjectRecord record;
    record.tag = 3;
    record.metatype = 0;
    objects.objects.emplace("aPickup_00", record);
    RetailTravelHooks travel;
    travel.objects = &objects;
    bool dead = false, finished = false;
    travel.vehicleExplosionFinished = [&](std::string_view name) -> std::optional<bool> {
        require(name == "aPickup_00", "+901 of the target");
        return finished;
    };
    const auto t = tables();
    RetailMissionCarMarks marks;
    std::vector<std::string> calls;
    RetailMissionHooks mission;
    mission.actorKilled = [&](std::string_view) { return dead; };
    mission.markLockTarget = [&](std::string_view name, bool marked) {
        require(name == "aPickup_00" && marked, "WaitKilled shows its target");
        calls.push_back("show");
        retailMissionCarShowHighlight(marks, t, 0, true);
        retailMissionCarDisplayOnMinimap(marks, true, true);
    };
    mission.clearKilledTarget = [&](std::string_view name) {
        require(name == "aPickup_00", "WaitKilled hides its target");
        calls.push_back("hide");
        retailMissionCarShowHighlight(marks, t, -1, true);
        retailMissionCarDisplayOnMinimap(marks, true, false);
    };
    const auto step = [&] {
        scripts.execute(0, 16, 0, [](const CityScriptCommand &, int32_t) { return false; }, [] {}, [] {}, false,
                        &travel, {}, &mission);
    };
    scripts.unlock(0, 0, 0);
    step();
    step();
    require(calls == std::vector<std::string>{"show", "show"} && marks.icon == 50 && marks.highlight &&
                marks.flags == 0x20u && marks.tracked,
            "alive: every frame shows highlight 0 (+44 = 50) and lists the car");
    dead = true;
    step();
    require(calls.size() == 3 && calls.back() == "show" && marks.tracked,
            "dead without +901: still waiting, still marked");
    finished = true;
    step();
    require(calls.size() == 4 && calls.back() == "hide" && marks.icon == 50 && !marks.highlight && !marks.flags &&
                !marks.tracked,
            "dead with +901: released, unmarked (+44 kept)");
}

// LevelObject::loadHighlights 0x316a85 over the retail ./Highlights.array, with the production owners
// vulkan.cpp composes: SceneNodeManager over an actor graph and the CGameFactory (RetailColladaSceneFactory).
void assets(const std::string &directory) {
    ResourceFileSystem files(directory);
    RetailColladaAnimatorDatabase animators(files);
    RetailActorGraph graph;
    RetailDeviceTimer timer;
    RetailColladaSceneFactory gameFactory(files, animators, RetailColladaSceneFactory::Kind::gameFactory);
    RetailScenePoolManager pools(graph, timer);
    RetailLevelObjectHighlights loaded;
    retailLoadHighlights(files, "./Highlights.array", pools, gameFactory, loaded);
    require(loaded.loaded && loaded.icons == std::vector<std::int32_t>{50, 46} && loaded.pools.size() == 2,
            "retail Highlights.array: icons 50, 46");
    require(pools.poolCount() == 2 && pools.pool(std::size_t(loaded.pools[0])).name() == "./target_thug.bdae" &&
                pools.pool(std::size_t(loaded.pools[1])).name() == "./target_car.bdae" &&
                pools.pool(0).minimum() == 6 && pools.pool(1).minimum() == 6,
            "s_highlights: findOrCreatePool(name, 6, CGameFactory) per highlight");
    RetailMissionCarMarks marks;
    retailMissionCarShowHighlight(marks, loaded, 0, true);
    retailMissionCarDisplayOnMinimap(marks, true, true);
    require(marks.icon == 50 && marks.highlight && marks.tracked, "WaitKilled's highlight 0: +44 = 50, listed");
}
} // namespace

int main(int argc, char **argv) {
    try {
        std::string directory;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--assets" && i + 1 < argc)
                directory = argv[++i];
            else
                throw std::invalid_argument("usage: retail_mission_car_marks_test [--assets <dir>]");
        }
        showHighlight();
        displayOnMinimap();
        waitKilledVehicle();
        if (!directory.empty())
            assets(directory);
        std::cout << "OG-306 mission car marks matched WaitKilled 0x33a526 / showHighlight 0x316d09 / "
                     "displayOnMinimap 0x33e975.\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "retail_mission_car_marks_test: " << error.what() << '\n';
        return 1;
    }
}
