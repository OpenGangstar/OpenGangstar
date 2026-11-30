// OG-235: the constructScene(true) animator tail of CColladaDatabase::constructScene(name, factory)
// 0x297ddc in the native factories (RetailGameBillboardFactory, RetailColladaSceneFactory as
// CGameFactory and CCarFactory), over RetailColladaAnimatorDatabase::attachSceneAnimator.
//
//   retail_collada_scene_tail_test                  the original-execution trace's shape
//   retail_collada_scene_tail_test --assets <dir>   also the Lock / Item glow billboards and every
//                                                   CCarFactory vehicle model, with and without
//                                                   animations, every CGameFactory resource (OG-246),
//                                                   and the original colour / CFloat applyValue oracle
//
// tests/retail_collada_scene_tail_original.inc is port/build/reviews/OG-235/og235_construct_scene.py's
// execution of the original 0x297ddc / 0x297d8d / 0x297c51 over fixture resources. The native
// gate (RetailColladaAnimatorDatabase::constructAnimator) is the SAnimation count: the reader
// rejects frame-list images and events tracks, so the "frame-list" and "events" rows are the
// original's, recorded but without a native counterpart resource.
#include "retail_collada_animator.h"

#include "filesystem.h"
#include "retail_actor_graph.h"
#include "retail_actor_scene.h"
#include "retail_billboard.h"
#include "retail_scene_pool.h"
#include "retail_timeline.h"
#include "world_session.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
#include "retail_collada_scene_tail_original.inc"
#include "retail_collada_animator_tracks_original.inc"

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> bool rejects(F &&f) {
    try {
        f();
    } catch (const std::exception &) {
        return true;
    }
    return false;
}

std::vector<std::string> original(const std::string &tag) {
    std::vector<std::string> out;
    const std::string prefix = tag + ": ";
    for (const char *line : og235OriginalTrace)
        if (std::string(line).rfind(prefix, 0) == 0)
            out.push_back(std::string(line).substr(prefix.size()));
    require(!out.empty(), "original trace has no case " + tag);
    return out;
}
std::size_t count(const std::vector<std::string> &lines, const std::string &head) {
    std::size_t n = 0;
    for (const auto &line : lines)
        n += line.rfind(head, 0) == 0 ? 1 : 0;
    return n;
}

// The observable projection of one constructScene(name, factory) call: the returned scene, the
// root's addAnimator calls (0 or 1) and whether the construction reference was dropped after it.
struct Projection {
    bool scene = false;
    std::size_t attached = 0;
    bool operator==(const Projection &other) const { return scene == other.scene && attached == other.attached; }
};
Projection originalProjection(const std::string &tag) {
    const auto lines = original(tag);
    Projection p;
    p.scene = lines.back().rfind("return " + tag + ".root", 0) == 0;
    p.attached = count(lines, "addAnimator " + tag + ".root " + tag + ".animator");
    if (p.attached) {
        // vt+0x7c, then the construction reference's drop, before ~CColladaDatabase.
        std::size_t add = 0;
        while (lines[add].rfind("addAnimator ", 0) != 0)
            ++add;
        require(lines.at(add + 1) == "drop " + tag + ".animator.refcounted" &&
                    lines.at(add + 2).rfind("~CColladaDatabase", 0) == 0,
                tag + ": the animator is dropped right after addAnimator");
    }
    return p;
}

void synthetic() {
    // Shape of the original execution: constructScene(name, factory) always runs the tail.
    for (const char *tag : {"animated", "animated-null-track", "frame-list", "events"}) {
        const auto p = originalProjection(tag);
        require(p.scene && p.attached == 1, std::string(tag) + ": the root carries the constructed animator");
        const auto lines = original(tag);
        require(count(lines, "factory.createAnimator factory ") == 1,
                std::string(tag) + ": the passed factory's createAnimator (vt+0xc) builds it");
    }
    for (const char *tag : {"static", "static-images"}) {
        const auto p = originalProjection(tag);
        require(p.scene && p.attached == 0 && count(original(tag), "factory.createAnimator") == 0,
                std::string(tag) + ": no SAnimation, frame-list image or events track: no animator");
    }
    for (const char *tag : {"null-scene", "missing"}) {
        const auto p = originalProjection(tag);
        require(!p.scene && p.attached == 0 && count(original(tag), "factory.createAnimator") == 0,
                std::string(tag) + ": NULL before constructAnimator");
    }
    // The CResFileManager byte +0x18 is cleared around the scene construction and restored.
    for (const char *line : og235OriginalTrace) {
        const std::string text(line);
        if (text.find("constructScene() const") != std::string::npos)
            require(text.find("byte18=0") != std::string::npos, "byte +0x18 cleared during the construction");
        if (text.find(": return ") != std::string::npos)
            require(text.find("byte18=90") != std::string::npos, "byte +0x18 restored");
    }
    std::cout << "original constructScene(name, factory) trace: "
              << sizeof og235OriginalTrace / sizeof og235OriginalTrace[0] << " lines checked\n";
}

// ------------------------------------------------------------ retail assets
struct Census {
    std::size_t animated = 0, plain = 0;
};

// One construction's native projection, checked against its library, and the animator facts the
// original tail fixes: the database's one library per name, a fresh animator per construction, the
// root list as the only owner (the construction reference dropped), bound to the root.
Projection check(RetailColladaAnimatorDatabase &database, RetailActorScene &scene, const std::string &name,
                 Census &census, std::map<std::string, const RetailColladaAnimator *> &previous) {
    auto &root = scene.root();
    const auto library = database.library(name);
    require(library != nullptr, name + ": the resource the scene loaded is present");
    const bool animated = library->animationCount != 0;
    Projection p{true, root.animatorCount()};
    if (!animated) {
        require(p.attached == 0, name + ": a resource without animations attaches nothing");
        ++census.plain;
        return p;
    }
    require(p.attached == 1, name + ": the root carries the resource's animator");
    auto *animator = dynamic_cast<RetailColladaAnimator *>(&root.firstAnimator());
    require(animator && &animator->source() == library.get(), name + ": the animator shares the cached library");
    require(animator->boundRoot() == &root, name + ": addAnimator bound the animator to the root");
    require(retailFirstAnimatorTimeline(root) == animator->timeline().get() && animator->timeline(),
            name + ": the first-animator timeline is the animator's fresh CTimelineController");
    auto &last = previous[name];
    require(last != animator, name + ": every construction has its own animator");
    last = animator;
    ++census.animated;
    return p;
}

// OG-246: the original CAnimationTrack::applyValue(int, void*, int&, bool) 0x28da89 of the colour and
// CFloat classes (port/build/reviews/OG-246/tools/og246_tracks.py) against the native animator of the
// same CGameFactory scene, detached (time % period, the times are below the period) at weight 1, mode 0
// (interpolate) and mode 1 (key only). A relocated colour base word is the resource's load address
// plus the word in both: the low 24 bits are compared relative to each side's address.
void originalTracks(FileSystemBase &files, RetailColladaAnimatorDatabase &database) {
    const char *const names[] = {"./p_smoke_00.bdae",     "./p_fire_00.bdae", "./car_light_00.bdae",
                                 "./p_explosion_00.bdae", "./p_sand_00.bdae", "./p_sand_01.bdae",
                                 "./p_blood_00.bdae",     "./car_light_01.bdae"};
    RetailColladaSceneFactory factory(files, database, RetailColladaSceneFactory::Kind::gameFactory);
    const auto *word = og246_original_tracks;
    const auto *end = word + sizeof og246_original_tracks / sizeof og246_original_tracks[0];
    const std::uint32_t load = *word++;
    const std::uint32_t tracks = *word++;
    std::map<std::uint32_t, std::shared_ptr<RetailActorScene>> built;
    std::size_t samples = 0, relocated = 0;
    for (std::uint32_t n = 0; n < tracks; ++n) {
        require(end - word >= 8, "original track header");
        const auto sceneIndex = word[0], sourceIndex = word[1], property = word[2], vptr = word[3];
        const auto first = static_cast<std::int32_t>(word[4]), last = static_cast<std::int32_t>(word[5]);
        const auto period = word[6], count = word[7];
        word += 8;
        auto &scene = built[sceneIndex];
        if (!scene)
            scene = factory.constructScene(names[sceneIndex]);
        const std::string name = names[sceneIndex];
        auto &animator = dynamic_cast<RetailColladaAnimator &>(scene->root().firstAnimator());
        require(animator.periodMs() == period && animator.commonCache(), name + ": the original period and cache");
        const auto &library = animator.source().tracks;
        std::size_t slot = library.size();
        for (std::size_t i = 0; i < library.size(); ++i)
            if (library[i].sourceIndex == sourceIndex)
                slot = i;
        require(slot < library.size(), name + ": the native library has the original track");
        const auto &track = library[slot];
        const bool colour = property < 28;
        require(track.property == property && track.keys.front().timeMs == first && track.keys.back().timeMs == last &&
                    track.transform == (colour ? CityAnimationTransform::materialColor
                                               : CityAnimationTransform::emitterParameter) &&
                    vptr == (colour ? (property == 21 ? 0x498444u : 0x49856cu) : 0x4996c4u),
                name + ": the original class and keys");
        const bool lastTrack = slot + 1 == library.size();
        const bool moved = colour && track.color->baseRelocated;
        const auto nativeLoad =
            moved ? static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(animator.source().image->data())) : 0;
        animator.setTimeline(nullptr);
        animator.setWeight(1);
        for (std::uint32_t s = 0; s < count; ++s, word += 4) {
            const auto t = word[0];
            animator.setMode(word[1] ? 0 : 1);
            animator.applyAnimationValues(t);
            std::uint32_t value;
            if (colour)
                value = animator.materialTarget(slot)->diffuse;
            else
                std::memcpy(&value, animator.parameterTarget(slot), 4);
            const bool same = moved ? (value >> 24) == (word[2] >> 24) &&
                                          ((value - nativeLoad) & 0xffffffu) == ((word[2] - load) & 0xffffffu)
                                    : value == word[2];
            require(same, name + ": track " + std::to_string(sourceIndex) + " at " + std::to_string(t) +
                              (word[1] ? " interpolated" : " key") + ": native " + std::to_string(value) +
                              " original " + std::to_string(word[2]));
            // The shared (common-cache) scratch is the last applied slot's selected key.
            if (lastTrack)
                require(static_cast<std::uint32_t>(animator.keyIndex(0)) == word[3], name + ": scratch key");
            ++samples;
        }
        relocated += moved ? 1 : 0;
    }
    require(word == end, "original track words consumed");
    std::cout << "OG-246 original applyValue 0x28da89: " << tracks << " tracks, " << samples << " samples identical ("
              << relocated << " relocated colour base words)\n";
}

void assets(const std::filesystem::path &directory) {
    ResourceFileSystem files(directory);
    RetailColladaAnimatorDatabase database(files);
    std::map<std::string, const RetailColladaAnimator *> previous;
    std::vector<std::shared_ptr<RetailActorScene>> keep; // keeps animators alive so identities stay distinct

    // CGameBillboardFactory: the Lock billboard and the Item glow pools.
    Census billboard;
    RetailGameBillboardFactory billboards(files, database);
    for (const char *name : {"./sfx_lock.bdae", "./collectible_glow.bdae", "./badge_glow.bdae"})
        for (int i = 0; i < 2; ++i) {
            auto scene = billboards.constructScene(name);
            const auto p = check(database, *scene, name, billboard, previous);
            std::cout << "CGameBillboardFactory " << name << " animators " << p.attached << '\n';
            require(!scene->root().locallyVisible(), std::string(name) + ": createScene's setParent(NULL) hid it");
            keep.push_back(std::move(scene));
        }

    // CGameFactory (OG-246): every LevelObject / pickup / weapon / effect-pool resource constructed
    // through 0x297ddc, including the particle and light pools whose material colour (21..25) and CFloat
    // emitter (28..46) tracks are now RetailColladaAnimator classes.
    Census game;
    RetailColladaSceneFactory gameFactory(files, database, RetailColladaSceneFactory::Kind::gameFactory);
    for (const char *name :
         {"./checkpoint_arrow.bdae", "./checkpoint_breifcase.bdae", "./checkpoint_drive.bdae",
          "./checkpoint_mission.bdae", "./checkpoint_race.bdae", "./checkpoint_race_start.bdae",
          "./checkpoint_store_candy.bdae", "./checkpoint_store_gun.bdae", "./checkpoint_store_rental.bdae",
          "./checkpoint_store_repair.bdae", "./checkpoint_walk.bdae", "./money.bdae", "./health_crate.bdae",
          "./armor_vest.bdae", "./badge.bdae", "./gun_ak47.bdae", "./gun_beretta.bdae", "./gun_camera.bdae",
          "./gun_customized_pgs.bdae", "./gun_rpg.bdae", "./gun_sniper.bdae", "./gun_uzi.bdae",
          "./blood_puddle.bdae", "./target_car.bdae", "./target_thug.bdae", "./cop_lights.bdae",
          "./p_smoke_00.bdae", "./p_fire_00.bdae", "./p_explosion_00.bdae", "./car_light_00.bdae",
          "./car_light_01.bdae", "./p_blood_00.bdae", "./p_sand_00.bdae", "./p_sand_01.bdae"}) {
        auto scene = gameFactory.constructScene(name);
        const auto p = check(database, *scene, name, game, previous);
        require(p.attached == 1, std::string(name) + ": the CGameFactory root carries its resource's animator");
        // The slots of the two OG-246 classes: the library effect's material and the emitter parameter.
        auto &animator = dynamic_cast<RetailColladaAnimator &>(scene->root().firstAnimator());
        std::size_t colour = 0, emitter = 0;
        for (std::size_t i = 0; i < animator.source().tracks.size(); ++i) {
            const auto &track = animator.source().tracks[i];
            if (track.transform == CityAnimationTransform::materialColor) {
                const RetailMaterialState *expected = nullptr;
                for (const auto &material : scene->materialLibrary())
                    if (!expected && material->effectUid() == track.target)
                        expected = &material->state();
                require(expected && animator.materialTarget(i) == expected,
                        std::string(name) + ": the colour track binds the library effect's SMaterial");
                ++colour;
            } else if (track.transform == CityAnimationTransform::emitterParameter) {
                const auto *parameter = retailEmitterParameter(track.property);
                require(scene->particleSystems().size() == 1 &&
                            animator.parameterTarget(i) ==
                                &(scene->particleSystems().front()->particleSystem()->system().settings.*
                                  (parameter->field)),
                        std::string(name) + ": the CFloat track binds its emitter's " + parameter->name);
                ++emitter;
            }
        }
        // The K08 / K09 vehicle timeline rows on the repairGlass (p_smoke_00) / repairLight (p_fire_00)
        // pool roots: getTimelineCtrl's +0x10 / +0x14 are the clip's range, then jumpTo / setScale.
        auto *timeline = retailFirstAnimatorTimeline(scene->root());
        require(timeline && timeline->startTime() == timeline->currentClipStart() &&
                    timeline->endTime() == timeline->currentClipEnd(),
                std::string(name) + ": the first-animator timeline's +0x10 / +0x14 are its clip's range");
        if (std::string(name) == "./p_smoke_00.bdae" || std::string(name) == "./p_fire_00.bdae") {
            const auto middle = static_cast<std::int32_t>(
                static_cast<float>(timeline->startTime() + timeline->endTime()) * 0.5f); // Update 0x313c96
            timeline->jumpTo(middle);
            timeline->setScale(1.0f);
            require(timeline->timeMs() == middle && timeline->getScale() == 1.0f, std::string(name) + ": timelineMiddle");
        }
        std::cout << "CGameFactory " << name << " animators " << p.attached << " colour " << colour << " emitter "
                  << emitter << '\n';
        keep.push_back(std::move(scene));
    }
    originalTracks(files, database);

    // CCarFactory: every vehicle model.
    Census car;
    RetailVehicleSceneBindings bindings(database);
    RetailColladaSceneFactory carFactory(files, database, RetailColladaSceneFactory::Kind::carFactory, &bindings);
    std::set<std::string> models;
    for (const auto &vehicle : loadCityVehicleMetatypes(files))
        models.insert(vehicle.model);
    for (const auto &model : models) {
        auto scene = carFactory.constructScene(model);
        const auto p = check(database, *scene, model, car, previous);
        std::cout << "CCarFactory " << model << " animators " << p.attached << '\n';
        keep.push_back(std::move(scene));
    }

    std::cout << "billboard " << billboard.animated << " animated / " << billboard.plain << " plain, car "
              << car.animated << " / " << car.plain << ", CGameFactory " << game.animated << " animated\n";
    require(billboard.animated && billboard.plain, "billboard scenes both with and without animations");
    require(car.animated && car.plain, "CCarFactory scenes both with and without animations");

    // The native projection of an animated and a plain construction equals the original's
    // "animated" / "static" rows; a missing resource throws natively (the pool rejects a NULL
    // scene instead of inventing one) where the original returns NULL.
    auto animatedScene = billboards.constructScene("./sfx_lock.bdae");
    require((Projection{true, animatedScene->root().animatorCount()} == originalProjection("animated")),
            "animated construction equals the original projection");
    std::string plainName;
    for (const char *name : {"./collectible_glow.bdae", "./badge_glow.bdae"})
        if (!database.library(name)->animationCount)
            plainName = name;
    if (!plainName.empty()) {
        auto plainScene = billboards.constructScene(plainName);
        require((Projection{true, plainScene->root().animatorCount()} == originalProjection("static")),
                "plain construction equals the original projection");
    }
    require(rejects([&] { billboards.constructScene("./missing_og235.bdae"); }) &&
                rejects([&] { gameFactory.constructScene("./missing_og235.bdae"); }),
            "a missing resource is refused, never a fabricated scene");
    std::cout << "factory constructScene(true) tails match the original projection\n";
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
                throw std::invalid_argument("usage: retail_collada_scene_tail_test [--assets <dir>]");
        }
        synthetic();
        if (!assetsDir.empty())
            assets(assetsDir);
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "retail_collada_scene_tail_test: " << error.what() << '\n';
        return 1;
    }
}
