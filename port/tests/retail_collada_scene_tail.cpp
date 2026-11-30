// OG-235: the constructScene(true) animator tail of CColladaDatabase::constructScene(name, factory)
// 0x297ddc in the native factories (RetailGameBillboardFactory, RetailColladaSceneFactory as
// CGameFactory and CCarFactory), over RetailColladaAnimatorDatabase::attachSceneAnimator.
//
//   retail_collada_scene_tail_test                  the original-execution trace's shape
//   retail_collada_scene_tail_test --assets <dir>   also the Lock / Item glow billboards and every
//                                                   CCarFactory vehicle model, with and without
//                                                   animations, and the CGameFactory blocker (its
//                                                   effect pool libraries need unported track classes)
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

    // CGameFactory: the GS3DStuff / vehicle effect pools. The blocker (WORLD_LOAD.md "Factory
    // animator tail (OG-235)"): each of these resources carries color (21..25) or CFloat emitter
    // (28..46) tracks the native core does not implement, so the reader rejects its library, and
    // the CGameFactory construction does not run the tail (its root carries no animator).
    std::size_t blocked = 0;
    RetailColladaSceneFactory gameFactory(files, database, RetailColladaSceneFactory::Kind::gameFactory);
    for (const char *name : {"./p_smoke_00.bdae", "./p_fire_00.bdae", "./p_explosion_00.bdae", "./car_light_00.bdae",
                             "./car_light_01.bdae", "./p_blood_00.bdae", "./p_sand_00.bdae", "./p_sand_01.bdae"}) {
        auto scene = gameFactory.constructScene(name);
        require(scene->root().animatorCount() == 0, std::string(name) + ": CGameFactory runs no tail yet");
        std::string why;
        try {
            database.library(name);
        } catch (const std::exception &error) {
            why = error.what();
        }
        require(why.find("Unsupported") != std::string::npos,
                std::string(name) + ": its animation library needs an unported track class");
        std::cout << "CGameFactory " << name << " blocked: " << why << '\n';
        ++blocked;
        keep.push_back(std::move(scene));
    }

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
              << car.animated << " / " << car.plain << ", CGameFactory blocked " << blocked << '\n';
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
