// OG-169: CColladaDatabase::constructAnimator 0x298069 (RetailColladaAnimator /
// RetailColladaAnimatorDatabase), the CRootSceneNode record and the Item glow
// pool setup (retailItemSetupSceneNode / RetailGameBillboardFactory).
//
//   retail_collada_animator_test                       synthetic checks
//   retail_collada_animator_test --assets <dir> [--dump <file>] [--clip-dump <file>]
//       also replays the original-execution profile of
//       port/build/reviews/OG-169/og169_animator.py over the five retail
//       DefaultFactory animator files and compares its FNV-1a digest with
//       retail_collada_animator_original.inc, and checks the root record of
//       the 21 CarFactory vehicle models and the Item glow pools.
//   OG-379: both modes also replay the clip sampling corpora (synthetic; with --assets every
//       anim_ingame.bdae clip) against retail_clip_sampling_fixtures.inc, the digests
//       port/build/reviews/OG-379/og379_clip.py takes from original execution of --clip-dump's output.
//   OG-386: plus selectorClip (clip channels whose sampler selector is 0) and the detached animator
//       corpora (RetailColladaAnimator with no timeline: detachedTime's time % period, then applyAt) on a
//       synthetic library and, with --assets, anim_ingame.bdae at Character's clip times; their digests come
//       from port/build/reviews/OG-386/og386_clip.py (CSceneNodeAnimator::addAnimationTrack 0x2af67d and
//       applyAnimationValues 0x2af335 under unicorn).
#include "retail_collada_animator.h"
#include "session_animation_rig.h"

#include "bres_scene.h"
#include "filesystem.h"
#include "game_assets.h"
#include "metatype_loader.h"
#include "retail_actor_animation_host.h"
#include "retail_actor_deformation.h"
#include "retail_actor_graph.h"
#include "retail_actor_resource.h"
#include "retail_animation.h"
#include "retail_billboard.h"
#include "retail_player.h"
#include "retail_scene_pool.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <process.h>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
#include "retail_collada_animator_original.inc"

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void rejects(F &&f, const std::string &message) {
    try {
        f();
    } catch (const std::exception &) {
        return;
    }
    throw std::runtime_error("Expected rejection: " + message);
}
std::uint32_t bits(float value) {
    std::uint32_t out;
    std::memcpy(&out, &value, 4);
    return out;
}
std::string hex8(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "%08x", value);
    return text;
}

// ------------------------------------------------------------ synthetic scene
const std::vector<std::string> uids = {
    "root-node", "wheel_front_right-node", "wheel_front_right-node1", "wheel_front_left-node",
    "wheel_front_left-node1", "wheel_back_left-node", "wheel_back_left-node1", "wheel_back_right-node",
    "wheel_back_right-node1", "left_door_front-node", "left_door_front01-node", "left_door_back-node",
    "right_door_front-node", "right_door_back-node"};

// The og169_animator.py SceneProbe model: one visual scene, root-node, the four
// wheels (each with its -node1 child) and five doors below it.
std::shared_ptr<RetailActorScene> probeScene() {
    auto source = std::make_shared<RetailActorSceneSource>();
    source->model.path = "./probe.bdae";
    auto add = [&](const std::string &uid, std::int32_t parent, std::array<float, 3> t) {
        CityNode node{};
        node.name = uid;
        node.jointName = uid;
        node.displayName = "display-" + uid;
        node.parent = parent;
        node.translation = t;
        node.rotation = {0, 0, 0, 1};
        node.scale = {1, 1, 1};
        source->model.nodes.push_back(node);
        return static_cast<std::int32_t>(source->model.nodes.size() - 1);
    };
    const auto root = add("root-node", -1, {10, 20, 30});
    const char *wheels[] = {"wheel_front_right", "wheel_front_left", "wheel_back_left", "wheel_back_right"};
    for (int i = 0; i < 4; ++i) {
        const float f = float(i);
        const auto wheel = add(std::string(wheels[i]) + "-node", root, {1 + f, 2 + f, 3 + f});
        add(std::string(wheels[i]) + "-node1", wheel, {0.5f, 0.25f, -0.5f});
    }
    const char *doors[] = {"left_door_front-node", "left_door_front01-node", "left_door_back-node",
                           "right_door_front-node", "right_door_back-node"};
    for (int i = 0; i < 5; ++i) {
        const float f = float(i);
        add(doors[i], root, {-1 - f, 4 + f, 0.75f});
    }
    source->model.visualScenes.push_back({"visual", "visual", 0, source->model.nodes.size()});
    return std::make_shared<RetailActorScene>(source);
}

// ------------------------------------------------------------ profile trace
struct Trace {
    std::ostringstream out;
    std::size_t lines = 0;
    void line(const std::string &text) {
        out << text << '\n';
        ++lines;
    }
};
std::uint64_t fnv1a(const std::string &text) {
    std::uint64_t value = 0xcbf29ce484222325ull;
    for (const unsigned char c : text) {
        value ^= c;
        value *= 0x100000001b3ull;
    }
    return value;
}

// The constructAnimation class of each property the retail animator files use.
std::string className(CityAnimationTransform c) {
    switch (c) {
    case CityAnimationTransform::translation: return "9CPositionE";
    case CityAnimationTransform::rotation: return "11CQuaternionE";
    case CityAnimationTransform::visibility: return "11CVisibilityE";
    case CityAnimationTransform::translationZ:
    case CityAnimationTransform::scale: break;
    }
    throw std::runtime_error("track class outside the retail DefaultFactory animators");
}

struct Profile {
    Trace &trace;
    std::string prefix;
    RetailColladaAnimator &animator;
    RetailActorScene &scene;
    const RetailTimeline *libraryless = nullptr;
    int step = 0;

    void line(const std::string &text) { trace.line(prefix + text); }
    std::string timeline() const {
        const auto &t = animator.timeline();
        if (!t)
            return "timeline null";
        std::ostringstream s;
        if (t.get() == libraryless) {
            s << "timeline time=" << t->timeMs() << " clips=0 loop=" << (t->getLoop() ? 1 : 0)
              << " scale=" << hex8(bits(t->getScale()));
            return s.str();
        }
        s << "timeline time=" << t->timeMs() << " clips=" << t->clipCount() << " current=" << t->currentClipIndex()
          << " start=" << t->currentClipStart() << " end=" << t->currentClipEnd()
          << " length=" << t->currentClipLength() << " loop=" << (t->getLoop() ? 1 : 0)
          << " scale=" << hex8(bits(t->getScale()));
        return s.str();
    }
    void state(const std::string &tag) {
        std::ostringstream s;
        s << tag << ' ' << timeline() << " scratch=";
        for (std::size_t i = 0; i < animator.bindingCount(); ++i)
            s << (i ? "," : "") << animator.keyIndex(i);
        line(s.str());
        for (const auto &uid : uids) {
            const auto *node = scene.root().findUid(uid);
            require(node, "probe node " + uid);
            std::ostringstream n;
            n << tag << " node " << uid << " pos=";
            for (int i = 0; i < 3; ++i)
                n << (i ? "," : "") << hex8(bits(node->position()[i]));
            n << " rot=";
            for (int i = 0; i < 4; ++i)
                n << (i ? "," : "") << hex8(bits(node->rotation()[i]));
            n << " scale=";
            for (int i = 0; i < 3; ++i)
                n << (i ? "," : "") << hex8(bits(node->scale()[i]));
            n << " flags=" << std::hex << (node->transformFlags() & 7) << std::dec
              << " visible=" << (node->locallyVisible() ? 1 : 0);
            line(n.str());
        }
    }
    void animate(std::uint32_t t) {
        animator.animateNode(scene.root(), t);
        state("a" + std::to_string(step++) + " t=" + std::to_string(t));
    }
};

void profile(Trace &trace, RetailColladaAnimatorDatabase &database, const std::string &file) {
    auto animator = database.constructAnimator("./" + file);
    require(animator != nullptr, "constructAnimator ./" + file);
    auto scene = probeScene();
    Profile p{trace, file + " ", *animator, *scene};
    std::ostringstream head;
    head << "animator length=" << animator->periodMs() << " mode=" << static_cast<std::uint32_t>(animator->getMode())
         << " weight=" << hex8(bits(animator->getWeight())) << " cache=" << (animator->commonCache() ? 1 : 0)
         << " bindings=" << animator->bindingCount() << " events=0";
    p.line(head.str());
    for (std::size_t i = 0; i < animator->bindingCount(); ++i) {
        const auto &track = animator->source().tracks[i];
        p.line("track " + std::to_string(i) + " class=" + className(track.transform) +
               " source=" + std::to_string(track.sourceIndex));
    }
    p.line(p.timeline());
    const auto &tl = *animator->timeline();
    for (std::int32_t i = 0; i < tl.clipCount(); ++i)
        p.line("clip " + std::to_string(i) + " " + tl.clipName(i) + " " + std::to_string(tl.clipStart(i)) + " " +
               std::to_string(tl.clipEnd(i)));
    scene->root().addAnimator(animator); // ISceneNode::addAnimator -> onBind -> forceBind
    std::string bound = "bound";
    for (std::size_t i = 0; i < animator->bindingCount(); ++i) {
        const auto *node = animator->target(i);
        bound += ' ';
        if (!node) {
            bound += "null";
            continue;
        }
        switch (animator->source().tracks[i].transform) {
        case CityAnimationTransform::translation:
        case CityAnimationTransform::translationZ: bound += node->uid() + ":position"; break;
        case CityAnimationTransform::rotation: bound += node->uid() + ":rotation"; break;
        case CityAnimationTransform::scale: bound += node->uid() + ":scale"; break;
        case CityAnimationTransform::visibility: bound += node->uid() + ":node"; break;
        }
    }
    p.line(bound);
    p.state("bind");
    for (std::uint32_t t : {1000u, 1100u, 1500u, 1999u, 2298u, 2299u, 2400u, 5000u})
        p.animate(t);
    const auto clip = std::min(4, animator->timeline()->clipCount() - 1);
    animator->timeline()->setClip(clip);
    animator->timeline()->setLoop(true);
    p.line("setClip " + std::to_string(clip) + " loop " + p.timeline());
    for (std::uint32_t t : {5100u, 5333u, 5700u, 6400u, 9000u})
        p.animate(t);
    animator->setMode(1);
    p.animate(9100);
    p.animate(9250);
    animator->setMode(0);
    animator->setWeight(0.5f);
    p.animate(9300);
    animator->setWeight(1.0f);
    auto ranged = std::make_shared<RetailTimeline>();
    ranged->setRange(0, 5000);
    ranged->jumpTo(1700);
    p.libraryless = ranged.get();
    animator->setTimeline(ranged);
    p.line("ranged " + p.timeline());
    for (std::uint32_t t : {9400u, 9400u, 9500u})
        p.animate(t);
    animator->setTimeline({});
    p.line("detached " + p.timeline());
    const auto length = animator->periodMs();
    for (std::uint32_t t : {0u, 1u, length / 2, length, length + 7, 0xffffffffu})
        p.animate(t);
}

// ------------------------------------------------------------ synthetic checks
CityAnimationLibraryTrack keys(std::uint32_t index, std::string target, CityAnimationTransform transform,
                               std::vector<CityAnimationLibraryKey> list, std::uint32_t selector = 1) {
    return {index, "source", std::move(target), transform, selector, 0, 1, CityAnimationKeys(std::move(list))};
}
std::shared_ptr<CityAnimationLibrary> syntheticSource(std::uint32_t cache) {
    auto source = std::make_shared<CityAnimationLibrary>();
    source->path = "./synthetic.bdae";
    source->commonCacheMetadata = cache;
    source->animationCount = 4; // record 2 is a NULL class the reader skipped
    source->tracks = {
        keys(0, "root-node", CityAnimationTransform::translation, {{0, {0, 0, 0, 0}}, {100, {10, 20, 30, 0}}}),
        keys(1, "missing-node", CityAnimationTransform::rotation, {{0, {0, 0, 0, 1}}, {50, {0, 0, 1, 0}}}),
        keys(3, "wheel_front_right-node1", CityAnimationTransform::visibility,
             {{0, {1, 0, 0, 0}}, {40, {0.999f, 0, 0, 0}}, {80, {1, 0, 0, 0}}})};
    source->clips.push_back({"first", 100, {}, CityAnimationSource{0, 0, 100}});
    source->clips.push_back({"second", 30, {}, CityAnimationSource{1, 50, 80}});
    return source;
}

void synthetic() {
    // Construction: timeline with clip 0, float-converted length, mode/weight.
    auto animator = RetailColladaAnimator::create(syntheticSource(0));
    require(animator->periodMs() == 100 && animator->getMode() == 0 && animator->getWeight() == 1.f &&
                !animator->commonCache() && animator->bindingCount() == 3,
            "constructed animator words");
    require(animator->timeline() && animator->timeline()->currentClipIndex() == 0 &&
                animator->timeline()->currentClipEnd() == 100 && animator->timeline()->timeMs() == 0,
            "ctor attaches a fresh timeline with clip 0");
    // addAnimationTrack 0x2af67d: start = minimum first key, end = the literal
    // smaller-last compare (100, 50, 80 -> 50), then setRange on the clip-backed
    // timeline jumps to the clip start.
    require(animator->rangeStartMs() == 0 && animator->rangeEndMs() == 50, "addAnimationTrack range words");
    require(retailColladaAnimatorTimeline(*animator) == animator->timeline().get(), "getTimelineCtrl identity");
    auto other = RetailColladaAnimator::create(syntheticSource(0));
    require(other->timeline() != animator->timeline(), "each construction owns its timeline");
    struct Foreign final : RetailActorSceneAnimator {
        void onBind(RetailActorSceneNode &) override {}
        void onUnbind(RetailActorSceneNode &) noexcept override {}
        void animateNode(RetailActorSceneNode &, std::uint32_t) override {}
    } foreign;
    rejects([&] { retailColladaAnimatorTimeline(foreign); }, "timeline of a foreign animator");
    {
        auto empty = syntheticSource(0);
        empty->clips.clear();
        rejects([&] { RetailColladaAnimator::create(empty); }, "empty clip library");
        auto none = syntheticSource(0);
        none->tracks.clear();
        rejects([&] { RetailColladaAnimator::create(none); }, "no bindings");
    }

    // Binding: masks, missing slot, visibility retains without a mask, same root no-op.
    auto scene = probeScene();
    auto &root = scene->root();
    root.addAnimator(animator);
    auto *rootNode = root.findUid("root-node");
    auto *wheel = root.findUid("wheel_front_right-node1");
    require(animator->boundRoot() == &root && animator->target(0) == rootNode && !animator->target(1) &&
                animator->target(2) == wheel,
            "forceBind resolves source target UIDs");
    require((rootNode->transformFlags() & 7) == 4 && (wheel->transformFlags() & 7) == 0 &&
                rootNode->boundAnimatorCount() == 1 && wheel->boundAnimatorCount() == 1 && root.animatorCount() == 1,
            "position mask 4, visibility retain only");
    animator->onBind(root);
    require(rootNode->boundAnimatorCount() == 1, "same-root bind is a no-op");

    // Timeline-driven apply: first update anchors (time stays 0).
    animator->animateNode(root, 1000);
    require(rootNode->position() == std::array<float, 3>{0, 0, 0} && wheel->locallyVisible(), "anchor frame");
    animator->animateNode(root, 1060); // timeline time ~60: interpolated position, visibility key 1 (< 1)
    const auto at = animator->timeline()->timeMs();
    require(at > 50 && at < 70 && rootNode->position()[0] > 5 && rootNode->position()[0] < 7 &&
                !wheel->locallyVisible() && animator->keyIndex(0) == 0 && animator->keyIndex(2) == 1,
            "interpolated position and CVisibility key value >= 1");
    animator->setMode(1);
    animator->animateNode(root, 1095); // time ~95, step: key 0 position, visibility key 2
    require(rootNode->position() == std::array<float, 3>{0, 0, 0} && wheel->locallyVisible(), "mode 1 steps");
    animator->setMode(0);
    animator->setWeight(0.25f);
    animator->setTimeline({});
    rootNode->setVisible(true);
    wheel->setVisible(false);
    animator->animateNode(root, 250); // detached: 250 % 100 = 50; weighted apply writes nothing
    require(rootNode->position() == std::array<float, 3>{0, 0, 0} && !wheel->locallyVisible() &&
                animator->keyIndex(2) == 1,
            "weighted apply only searches");
    animator->setWeight(1);
    animator->animateNode(root, 0xffffffffu); // 4294967295 % 100 = 95
    require(std::abs(rootNode->position()[0] - 9.5f) < 1e-5f && wheel->locallyVisible() &&
                animator->keyIndex(2) == 2,
            "detached unsigned modulo");

    // Common cache: every slot uses binding 0's scratch.
    auto shared = RetailColladaAnimator::create(syntheticSource(5));
    auto sharedScene = probeScene();
    sharedScene->root().addAnimator(shared);
    shared->setTimeline({});
    shared->animateNode(sharedScene->root(), 45);
    require(shared->commonCache() && shared->keyIndex(0) == 1 && shared->keyIndex(2) == 0,
            "common cache writes the first scratch");

    // onUnbind clears matching target UIDs and keeps the root.
    animator->onUnbind(*wheel);
    require(!animator->target(2) && animator->target(0) == rootNode && animator->boundRoot() == &root,
            "forceUnbind by UID");
    // A zero-length detached animator is the original division by zero.
    auto flat = syntheticSource(0);
    for (auto &track : flat->tracks)
        track.keys = {track.keys.front()};
    auto zero = RetailColladaAnimator::create(flat);
    require(zero->periodMs() == 0, "zero length");
    zero->setTimeline({});
    rejects([&] { zero->animateNode(root, 1); }, "detached zero length");

    // Database: a missing resource is NULL (CResFileManager::load NULL).
    const auto directory = std::filesystem::temp_directory_path() /
                           ("og169-empty-" + std::to_string(_getpid()) + "-" +
                            std::to_string(reinterpret_cast<std::uintptr_t>(&flat)));
    std::filesystem::create_directories(directory);
    {
        ResourceFileSystem files(directory);
        RetailColladaAnimatorDatabase database(files);
        require(database.constructAnimator("./anim_car_explode.bdae") == nullptr, "missing file is NULL");
        rejects([&] { database.constructAnimator(std::string("a\0b", 3)); }, "embedded NUL");
    }
    std::filesystem::remove_all(directory);

    // Item::setupSceneNode over the real pool manager and a recording factory.
    struct Clock final : RetailScenePoolTimer {
        std::uint32_t getRealTime() override { return 7; }
    } clock;
    struct Factory final : RetailScenePoolFactory {
        std::vector<std::string> names;
        std::shared_ptr<RetailActorScene> constructScene(const std::string &name) override {
            names.push_back(name);
            return probeScene();
        }
    } billboards;
    RetailActorGraph graph;
    RetailScenePoolManager pools(graph, clock);
    auto badge = probeScene(); // no glow dummy: badge branch with a NULL lookup
    void *parameters[2] = {reinterpret_cast<void *>(1), nullptr};
    retailItemSetupSceneNode(*badge, 3, pools, billboards, 2, parameters);
    require(parameters[0] == nullptr && reinterpret_cast<std::intptr_t>(parameters[1]) == 0 &&
                pools.poolCount() == 1 && pools.pool(0).name() == "./badge_glow.bdae" && pools.pool(0).size() == 3 &&
                pools.pool(0).factory() == &billboards && billboards.names.size() == 3,
            "badge glow pool of the minimum");
    auto collectibleSource = std::make_shared<RetailActorSceneSource>();
    collectibleSource->model.path = "./collectible_item.bdae";
    CityNode glow{};
    glow.name = "collectible_glow_dummy-node";
    glow.parent = -1;
    glow.rotation = {0, 0, 0, 1};
    glow.scale = {1, 1, 1};
    collectibleSource->model.nodes.push_back(glow);
    collectibleSource->model.visualScenes.push_back({"visual", "visual", 0, 1});
    auto collectible = std::make_shared<RetailActorScene>(collectibleSource);
    retailItemSetupSceneNode(*collectible, 3, pools, billboards, 2, parameters);
    require(parameters[0] == collectible->root().findUid("collectible_glow_dummy-node") && parameters[0] &&
                reinterpret_cast<std::intptr_t>(parameters[1]) == 1 && pools.pool(1).name() == "./collectible_glow.bdae" &&
                pools.pool(1).size() == 6,
            "collectible glow pool of twice the minimum");
    retailItemSetupSceneNode(*badge, 4, pools, billboards, 2, parameters);
    require(reinterpret_cast<std::intptr_t>(parameters[1]) == 0 && pools.pool(0).size() == 4,
            "an existing pool grows to the larger minimum");
    rejects([&] { retailItemSetupSceneNode(*badge, 3, pools, billboards, 1, parameters); }, "count below two");

    // OG-235: the first-animator view (*getAnimators().begin()) and its getTimelineCtrl.
    {
        auto viewScene = probeScene();
        auto &viewRoot = viewScene->root();
        rejects([&] { viewRoot.firstAnimator(); }, "empty animator list: the original reads the sentinel");
        rejects([&] { retailFirstAnimatorTimeline(viewRoot); }, "empty animator list timeline");
        auto firstAnimator = RetailColladaAnimator::create(syntheticSource(0));
        auto secondAnimator = RetailColladaAnimator::create(syntheticSource(0));
        viewRoot.addAnimator(firstAnimator);
        viewRoot.addAnimator(secondAnimator);
        require(viewRoot.animatorCount() == 2 && &viewRoot.firstAnimator() == firstAnimator.get() &&
                    retailFirstAnimatorTimeline(viewRoot) == firstAnimator->timeline().get() &&
                    retailFirstAnimatorTimeline(viewRoot) != secondAnimator->timeline().get(),
                "first animator is the first addAnimator, its timeline the vt+0x44 controller");
        firstAnimator->setTimeline({});
        require(retailFirstAnimatorTimeline(viewRoot) == nullptr, "a detached first animator has a NULL controller");
        viewRoot.removeAnimator(*firstAnimator);
        require(&viewRoot.firstAnimator() == secondAnimator.get(), "removal exposes the next animator");
        struct Plain final : RetailActorSceneAnimator {
            void onBind(RetailActorSceneNode &) override {}
            void onUnbind(RetailActorSceneNode &) noexcept override {}
            void animateNode(RetailActorSceneNode &, std::uint32_t) override {}
        };
        auto plainScene = probeScene();
        plainScene->root().addAnimator(std::make_shared<Plain>());
        rejects([&] { retailFirstAnimatorTimeline(plainScene->root()); },
                "getTimelineCtrl of an animator without a native vt+0x44 owner");
    }
    std::cout << "synthetic Collada animator, root record and Item glow checks passed\n";
}

// ------------------------------------------------------------ retail assets
void assets(const std::filesystem::path &directory, const std::string &dumpPath) {
    ResourceFileSystem files(directory);
    RetailColladaAnimatorDatabase database(files);
    Trace trace;
    for (const char *file : {"anim_car_explode.bdae", "anim_cardoors_hi_left.bdae", "anim_cardoors_hi_right.bdae",
                             "anim_cardoors_low_left.bdae", "anim_cardoors_low_right.bdae"})
        profile(trace, database, file);
    const auto text = trace.out.str();
    if (!dumpPath.empty()) {
        std::ofstream out(dumpPath, std::ios::binary);
        out << text;
        require(bool(out), "write dump " + dumpPath);
    }
    const auto digest = fnv1a(text);
    std::cout << "original profile: " << trace.lines << " lines, digest 0x" << std::hex << digest << std::dec << '\n';
    require(trace.lines == og169OriginalLines && digest == og169OriginalDigest,
            "native profile differs from the original-execution trace (og169_animator.py)");

    // The resource cache: one decoded library per name, fresh animators.
    auto first = database.constructAnimator("./anim_car_explode.bdae");
    auto second = database.constructAnimator("./anim_car_explode.bdae");
    require(first && second && first != second && &first->source() == &second->source() &&
                first->timeline() != second->timeline(),
            "CResFileManager cache shares the library, not the animator");
    require(database.constructAnimator("./anim_car_missing.bdae") == nullptr, "missing retail resource is NULL");

    // CRootSceneNode record of every CarFactory vehicle model; the explosion and
    // door animators bound to the real vehicle scene.
    std::set<std::string> models;
    for (const auto &vehicle : loadCityVehicleMetatypes(files))
        models.insert(vehicle.model);
    const auto city = loadCityAssets(files);
    for (const auto &district : city.districts)
        for (const auto &vehicle : district.vehicles)
            models.insert(vehicle.model);
    require(models.size() == 21, "21 CarFactory vehicle models");
    RetailVehicleSceneBindings bindings(database); // what a production RetailVehicleHost forwards to
    for (const auto &model : models) {
        auto scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::load(files, model));
        rejects([&] { bindings.rootRecord(*scene); }, "root record before the composition registers");
        auto pipeline = RetailActorDeformationPipeline::create(scene, RetailColladaFactory::carFactory);
        bindings.registerComposition(pipeline);
        const RetailActorSceneMesh *morph = nullptr;
        for (const auto &mesh : scene->meshes())
            if (mesh->skin() && mesh->baseMesh().morphRuntime())
                morph = &mesh->baseMesh();
        require(morph != nullptr, model + " body morph");
        require(&retailRootSceneNodeRecord(*pipeline) == &pipeline->process(*morph) &&
                    bindings.rootRecord(*scene) == &pipeline->process(*morph) &&
                    pipeline->process(*morph).kind() == RetailDeformationMesh::Kind::morph,
                model + " root record is the CCarMorphingMesh");
        auto constructed = bindings.constructAnimator("./anim_car_explode.bdae");
        auto explosion = std::dynamic_pointer_cast<RetailColladaAnimator>(constructed);
        require(explosion && bindings.animatorTimeline(*constructed) == explosion->timeline().get() &&
                    bindings.animatorTimeline(*constructed),
                model + " explosion animator and timeline");
        scene->root().addAnimator(explosion);
        std::size_t resolved = 0;
        for (std::size_t i = 0; i < explosion->bindingCount(); ++i)
            resolved += explosion->target(i) ? 1 : 0;
        std::cout << "vehicle " << model << " explode targets " << resolved << "/" << explosion->bindingCount();
        for (const char *door : {"./anim_cardoors_hi_left.bdae", "./anim_cardoors_hi_right.bdae",
                                 "./anim_cardoors_low_left.bdae", "./anim_cardoors_low_right.bdae"}) {
            auto animator = database.constructAnimator(door);
            scene->root().addAnimator(animator);
            std::size_t doorTargets = 0;
            for (std::size_t i = 0; i < animator->bindingCount(); ++i)
                doorTargets += animator->target(i) ? 1 : 0;
            std::cout << ' ' << doorTargets << '/' << animator->bindingCount();
        }
        std::cout << '\n';
        explosion->animateNode(scene->root(), 1000);
        explosion->animateNode(scene->root(), 1700);
        const auto advanced = explosion->timeline()->timeMs();
        require(advanced >= 699 && advanced <= 700, model + " explosion timeline advances");
    }
    {
        // A DefaultFactory scene without a morph has an empty morph list.
        auto scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::load(files, "./badge_glow.bdae"));
        auto pipeline = RetailActorDeformationPipeline::create(scene);
        rejects([&] { retailRootSceneNodeRecord(*pipeline); }, "empty morph list");
    }

    // Item glow: every retail model carrying a glow dummy, through the real
    // pool manager and CGameBillboardFactory.
    struct Clock final : RetailScenePoolTimer {
        std::uint32_t getRealTime() override { return 0; }
    } clock;
    RetailActorGraph graph;
    RetailScenePoolManager pools(graph, clock);
    RetailGameBillboardFactory billboards(files, database);
    std::map<std::string, std::string> glowModels;
    for (const auto &entry : std::filesystem::directory_iterator(directory)) {
        if (entry.path().extension() != ".bdae")
            continue;
        std::ifstream in(entry.path(), std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        for (const char *dummy : {"collectible_glow_dummy-node", "badge_glow_dummy-node"})
            if (bytes.find(std::string(dummy) + '\0') != std::string::npos)
                glowModels[entry.path().filename().string()] = dummy;
    }
    require(!glowModels.empty(), "retail models with an Item glow dummy");
    for (const auto &[model, dummy] : glowModels) {
        auto scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::load(files, "./" + model));
        void *parameters[2] = {};
        retailItemSetupSceneNode(*scene, 2, pools, billboards, 2, parameters);
        const bool collectible = scene->root().findUid("collectible_glow_dummy-node") != nullptr;
        const auto pool = static_cast<std::size_t>(reinterpret_cast<std::intptr_t>(parameters[1]));
        require(parameters[0] == scene->root().findUid(dummy) && parameters[0] &&
                    pools.pool(pool).name() == (collectible ? "./collectible_glow.bdae" : "./badge_glow.bdae") &&
                    pools.pool(pool).size() == (collectible ? 4u : 2u),
                model + " Item glow setup");
        std::cout << "item " << model << ' ' << dummy << " pool " << pools.pool(pool).name() << '\n';
    }
    for (std::size_t i = 0; i < pools.poolCount(); ++i)
        for (std::size_t n = 0; n < pools.pool(i).size(); ++n) {
            auto &scene = pools.pool(i).node(n).scene();
            require(!scene.root().locallyVisible() && !billboards.billboard(scene).visible() &&
                        billboards.billboard(scene).parent() == 0,
                    "CustomBillboardSceneNode root starts hidden without a parent");
        }
    std::cout << glowModels.size() << " Item glow models, " << pools.poolCount() << " billboard pools\n";
}

// ------------------------------------------------------------ OG-379 clip sampling corpus
// readClipIndexed's clip channels are the whole library track plus the clip start; a clip-relative time
// t samples it at start + t (CSceneNodeAnimator::applyAnimationValues 0x2af335 hands applyValue the
// timeline's absolute time, CTimelineController+4). port/build/reviews/OG-379/og379_clip.py replays both
// corpora on the original CAnimationTrack::applyValue(int, void*, int&, bool) 0x28da89 (constructAnimation
// 0x297495 tracks: synthetic SAnimation records, and the relocated retail anim_ingame.bdae) at the absolute
// time it computes itself from the clip record, and writes the digests of retail_clip_sampling_fixtures.inc.
// Here the animator applies the track to a node (session_animation_rig.h).
struct ClipFixture {
    const char *name;
    std::uint64_t digest;
};
const ClipFixture og379ClipFixtures[] = {
#include "retail_clip_sampling_fixtures.inc"
};

std::uint64_t clipFnv(std::uint64_t hash, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        hash ^= (value >> (8 * i)) & 0xff;
        hash *= 1099511628211ull;
    }
    return hash;
}
std::uint64_t clipDigest(const std::vector<std::uint32_t> &words) {
    auto hash = clipFnv(14695981039346656037ull, std::uint32_t(words.size()));
    for (const auto word : words)
        hash = clipFnv(hash, word);
    return hash;
}
// applyValue's target lanes: CPosition / CScale write a vector3df, CPositionZ its +8 lane, the
// quaternion classes four floats.
std::size_t clipLanes(CityAnimationTransform transform) {
    switch (transform) {
    case CityAnimationTransform::translationZ: return 1;
    case CityAnimationTransform::rotation: return 4;
    default: return 3;
    }
}
void clipSample(const CityAnimationChannel &channel, std::int32_t relative, RetailAnimationInterpolation mode,
                std::vector<std::uint32_t> &words) {
    const auto value = session_animation::sample(channel, relative, mode);
    for (std::size_t lane = 0; lane < clipLanes(channel.transform); ++lane)
        words.push_back(bits(value[lane]));
}
std::vector<std::int32_t> clipRelatives(std::int32_t duration) {
    return {0, 1, duration / 3, duration / 2, duration - 1, duration};
}
void clipCheck(const char *name, const std::vector<std::uint32_t> &words) {
    const auto found = std::find_if(std::begin(og379ClipFixtures), std::end(og379ClipFixtures),
                                    [&](const auto &fixture) { return std::string(fixture.name) == name; });
    std::ostringstream text;
    text << std::hex << clipDigest(words);
    std::cout << "OG-379 / OG-386 " << name << ": " << words.size() << " words, digest 0x" << text.str() << '\n';
    require(found != std::end(og379ClipFixtures) && found->digest == clipDigest(words),
            std::string("OG-379 clip sampling differs from the original execution: ") + name + " (native 0x" +
                text.str() + ")");
}
template <class T> void clipJsonList(std::ostream &out, const std::vector<T> &values) {
    out << '[';
    for (std::size_t i = 0; i < values.size(); ++i)
        out << (i ? "," : "") << values[i];
    out << ']';
}

struct ClipTrackSpec {
    std::uint32_t property; // SChannel+8: 1 translation, 4 Z, 5 rotation, 10 scale
    std::vector<std::int32_t> times;
    std::vector<std::array<std::int32_t, 2>> clips; // {start, duration}
};
CityAnimationTransform clipTransform(std::uint32_t property) {
    return property == 1 ? CityAnimationTransform::translation
           : property == 4 ? CityAnimationTransform::translationZ
           : property == 5 ? CityAnimationTransform::rotation
                           : CityAnimationTransform::scale;
}

std::vector<std::uint32_t> clipCorpus(const char *key, const std::vector<ClipTrackSpec> &specs, std::uint32_t selector,
                                      std::ostream *json);
// OG-386: the values of synthetic key k of spec s (shared by the clip and detached corpora).
std::array<float, 4> clipValue(CityAnimationTransform transform, std::size_t s, std::size_t k) {
    std::array<float, 4> value{};
    if (transform == CityAnimationTransform::rotation) {
        const float angle = 0.4f + 0.7f * float(k) + 0.3f * float(s);
        const float c = std::cos(angle), sn = std::sin(angle);
        value = {sn * 0.48f, -sn * 0.6f, sn * 0.64f, k % 3 == 2 ? -c : c};
    } else {
        for (std::size_t c = 0; c < 3; ++c)
            value[c] = float(k) * 7.25f - float(c) * 3.5f + float(s) * 0.125f - (k == 1 ? 40.f : 0.f);
    }
    return value;
}

// Clips whose edges fall between keys, before the first or past the last key, over decreasing and equal
// times, a single key and an int32-wrapping key difference.
std::vector<std::uint32_t> clipSynthetic(std::ostream *json) {
    constexpr std::int32_t lo = -2147483000, hi = 2147483000;
    const std::vector<ClipTrackSpec> specs{
        {1, {0, 100, 200, 300, 400}, {{50, 100}, {0, 400}, {-50, 100}, {350, 200}, {125, 50}}},
        {4, {0, 100, 200, 300, 400}, {{50, 100}, {250, 175}}},
        {5, {0, 100, 200, 300, 400}, {{50, 100}, {0, 400}, {330, 140}}},
        {10, {0, 100, 200, 300, 400}, {{50, 100}, {-30, 60}}},
        {1, {0, 100, 50, 200, 150}, {{25, 150}, {60, 90}, {0, 200}}},
        {5, {0, 100, 50, 200, 150}, {{25, 150}, {140, 70}}},
        {1, {300, 200, 100, 0}, {{50, 200}, {-10, 400}}},
        {4, {0, 0, 100, 100, 200}, {{0, 200}, {50, 100}, {100, 1}}},
        {1, {-500, 900, 1000, -200, 1500}, {{0, 1000}, {950, 600}, {-600, 300}}},
        {1, {42}, {{0, 100}, {40, 4}}},
        {5, {10, 90}, {{0, 100}, {50, 1}}},
        {1, {lo, hi}, {{lo, 3000}, {hi - 3000, 3000}}},
        {1, {0, 899, 1000, 1999}, {{500, 400}, {900, 100}, {899, 2}}},
    };
    return clipCorpus("synthetic", specs, 1, json);
}

// OG-386: the sampler selector comes from the track (CityAnimationChannel::interpolationSelector), not the
// caller: CAnimationTrack::applyValue 0x28da89 applies key k alone when sampler word 0 is 0, even with the
// animator's interpolate flag set. No retail transform track has selector 0, so this corpus is synthetic.
std::vector<std::uint32_t> clipSelector(std::ostream *json) {
    const std::vector<ClipTrackSpec> specs{
        {1, {0, 100, 200, 300, 400}, {{50, 100}, {0, 400}}},
        {4, {0, 100, 50, 200}, {{25, 150}}},
        {5, {0, 100, 200, 300, 400}, {{50, 100}, {330, 140}}},
        {10, {-100, 0, 0, 100}, {{-50, 120}}},
    };
    return clipCorpus("selector", specs, 0, json);
}

// One corpus: every spec's channel (selector `selector`) sampled at each clip's relatives, step and linear.
std::vector<std::uint32_t> clipCorpus(const char *key, const std::vector<ClipTrackSpec> &specs, std::uint32_t selector,
                                      std::ostream *json) {
    std::vector<std::uint32_t> words;
    if (json)
        *json << (std::string(key) == "synthetic" ? "{" : ",") << '"' << key << "\":{\"selector\":" << selector
              << ",\"tracks\":[";
    for (std::size_t s = 0; s < specs.size(); ++s) {
        const auto &spec = specs[s];
        const auto transform = clipTransform(spec.property);
        std::vector<CityAnimationKey> keys;
        std::vector<std::uint32_t> valueBits;
        for (std::size_t k = 0; k < spec.times.size(); ++k) {
            CityAnimationKey key{spec.times[k], clipValue(transform, s, k)};
            for (std::size_t lane = 0; lane < (transform == CityAnimationTransform::translationZ ? 1u
                                                : transform == CityAnimationTransform::rotation ? 4u : 3u);
                 ++lane)
                valueBits.push_back(bits(key.value[lane]));
            keys.push_back(key);
        }
        CityAnimationChannel channel{{}, transform, CityAnimationKeys(keys), "synthetic"};
        channel.interpolationSelector = selector;
        std::vector<std::int32_t> clipWords;
        for (const auto &[start, duration] : spec.clips) {
            channel.clipStartMs = start;
            for (const auto relative : clipRelatives(duration))
                for (const auto mode : {RetailAnimationInterpolation::step, RetailAnimationInterpolation::linear})
                    clipSample(channel, relative, mode, words);
            clipWords.push_back(start);
            clipWords.push_back(duration);
        }
        if (json) {
            *json << (s ? "," : "") << "{\"property\":" << spec.property << ",\"times\":";
            clipJsonList(*json, spec.times);
            *json << ",\"values\":";
            clipJsonList(*json, valueBits);
            *json << ",\"clips\":";
            clipJsonList(*json, clipWords);
            *json << '}';
        }
    }
    if (json) {
        *json << "],\"out\":";
        clipJsonList(*json, words);
        *json << '}';
    }
    return words;
}

// Every anim_ingame.bdae clip and track (the shared Character library): its start, end and the samples
// between. Clip 1 (car_close_door_from_inside_hi_left, 500..900) ends between keys 899 and 1000 on all
// 24 tracks: the original interpolates across that boundary.
std::vector<std::uint32_t> clipRetail(const std::filesystem::path &directory, std::ostream *json) {
    ResourceFileSystem files(directory);
    const auto library = std::make_shared<const CityAnimationLibrary>(loadCityAnimationLibrary(files, "./anim_ingame.bdae"));
    const auto clips = cityAnimationCatalog(*library);
    session_animation::Player player(library); // the 24 tracks at once, as a Character's animator applies them
    require(clips.size() == 213, "anim_ingame.bdae clip catalogue");
    std::vector<std::uint32_t> words;
    for (const auto &clip : clips) {
        require(clip.channels.size() == 24 && clip.source, "anim_ingame.bdae binds 24 transform tracks per clip");
        const auto relatives = clipRelatives(std::int32_t(clip.durationMs));
        std::vector<std::vector<std::array<float, 4>>> samples; // [relative][track]
        for (const auto relative : relatives) {
            player.at(clip.source->startMs + relative);
            auto &row = samples.emplace_back();
            for (std::size_t track = 0; track < clip.channels.size(); ++track)
                row.push_back(player.value(track));
        }
        for (std::size_t track = 0; track < clip.channels.size(); ++track) {
            const auto &channel = clip.channels[track];
            require(channel.clipStartMs == clip.source->startMs && &channel.keys[0] == &library->tracks[track].keys[0],
                    "Clip channel carries the clip start and is the track of the same index");
            for (const auto &row : samples)
                for (std::size_t lane = 0; lane < clipLanes(channel.transform); ++lane)
                    words.push_back(bits(row[track][lane]));
        }
    }
    if (json) {
        *json << ",\"retail\":{\"out\":";
        clipJsonList(*json, words);
        *json << '}';
    }
    return words;
}

// ------------------------------------------------------------ OG-386 detached animator corpora
// RetailColladaAnimator with its timeline detached (setTimelineCtrl(NULL)): applyAnimationValues takes
// detachedTime (time % period, __aeabi_uidivmod 0x2af422) and applies every bound slot (applyAt). This is
// the path Character's plain animator takes (RetailActorPose, which advanceRetailAnimation evaluates):
// Character::updateAnimation 0x2f3489 hands it start + (cursor % length). Each profile row applies once and
// records, per track in source order, its target's lanes (CPosition / CScale x y z, CPositionZ z, the
// quaternion x y z w) and then every slot's scratch key index. Rows run in sequence: a weighted row writes
// no target, so the targets carry over, as in the original.
struct DetachedRow {
    std::uint32_t time;
    std::int32_t mode;
    float weight;
};
std::shared_ptr<RetailActorScene> detachedScene(const CityAnimationLibrary &library) {
    auto source = std::make_shared<RetailActorSceneSource>();
    source->model.path = "./detached.bdae";
    const auto add = [&](const std::string &uid, std::int32_t parent) {
        CityNode node{};
        node.name = uid;
        node.jointName = uid;
        node.displayName = "display-" + uid;
        node.parent = parent;
        node.translation = {0, 0, 0};
        node.rotation = {0, 0, 0, 1};
        node.scale = {1, 1, 1};
        source->model.nodes.push_back(node);
    };
    add("detached-root", -1);
    std::set<std::string> targets;
    for (const auto &track : library.tracks)
        if (targets.insert(track.target).second)
            add(track.target, 0);
    source->model.visualScenes.push_back({"visual", "visual", 0, source->model.nodes.size()});
    return std::make_shared<RetailActorScene>(source);
}
std::vector<std::uint32_t> detachedProfile(const std::shared_ptr<const CityAnimationLibrary> &library,
                                           const std::vector<DetachedRow> &rows) {
    auto animator = RetailColladaAnimator::create(library);
    animator->setTimeline({}); // setTimelineCtrl(NULL) 0x288249: the detached branch
    auto scene = detachedScene(*library);
    auto &root = scene->root();
    root.addAnimator(animator);
    std::vector<std::uint32_t> words{animator->periodMs()};
    for (const auto &row : rows) {
        animator->setMode(row.mode);
        animator->setWeight(row.weight);
        animator->animateNode(root, row.time);
        for (std::size_t i = 0; i < library->tracks.size(); ++i) {
            const auto &track = library->tracks[i];
            const auto *node = root.findUid(track.target);
            require(node && animator->target(i) == node, "Detached corpus binds every target");
            switch (track.transform) {
            case CityAnimationTransform::translationZ: words.push_back(bits(node->position()[2])); break;
            case CityAnimationTransform::rotation:
                for (const float v : node->rotation())
                    words.push_back(bits(v));
                break;
            case CityAnimationTransform::scale:
                for (const float v : node->scale())
                    words.push_back(bits(v));
                break;
            default:
                for (const float v : node->position())
                    words.push_back(bits(v));
            }
        }
        for (std::size_t i = 0; i < library->tracks.size(); ++i)
            words.push_back(std::uint32_t(animator->keyIndex(i)));
    }
    animator->setWeight(1);
    return words;
}
void detachedJsonRows(std::ostream &out, const std::vector<DetachedRow> &rows) {
    out << '[';
    for (std::size_t i = 0; i < rows.size(); ++i)
        out << (i ? "," : "") << '[' << rows[i].time << ',' << rows[i].mode << ',' << bits(rows[i].weight) << ']';
    out << ']';
}
// The times every library gets: below and at the period, past it, and the uint32 extremes, under mode 0,
// mode 1 (step) and the weighted branch (weight 0.5; unreachable in the original, see notes: the
// search-only weighted applyValue 0x28d89d).
std::vector<DetachedRow> detachedWrapRows(std::uint32_t period, std::vector<std::uint32_t> extra) {
    std::vector<std::uint32_t> times{0, 1, period - 1, period, period + 1, 2 * period + 5, 0x7fffffffu, 0x80000000u,
                                     0xffffffffu};
    times.insert(times.end(), extra.begin(), extra.end());
    std::vector<DetachedRow> rows;
    for (const auto mode : {0, 1})
        for (const auto time : times)
            rows.push_back({time, mode, 1.f});
    for (const auto time : {period + 1, 0xffffffffu})
        rows.push_back({time, 0, 0.5f});
    rows.push_back({period + 7, 0, 1.f});
    return rows;
}
// A synthetic library whose first keys are not 0 (so the period, max f2iz(last - first), is below the
// largest key time and the modulo is not the identity on it), with decreasing and equal key times and a
// selector-0 track, under both common-cache settings (byte +0x34).
std::vector<std::uint32_t> detachedSynthetic(std::ostream *json) {
    const std::vector<std::array<std::int32_t, 2>> shape{{1, 1}, {4, 1}, {5, 1}, {10, 1}, {1, 0}};
    const std::vector<std::vector<std::int32_t>> times{
        {100, 200, 300, 600}, {-50, 0, 250}, {100, 400, 350, 700}, {0, 0, 900}, {100, 500}};
    std::vector<std::uint32_t> words;
    if (json)
        *json << ",\"detachedSynthetic\":{\"tracks\":[";
    for (const std::uint32_t cache : {0u, 5u}) {
        auto library = std::make_shared<CityAnimationLibrary>();
        library->path = "./detached-synthetic.bdae";
        library->commonCacheMetadata = cache;
        library->animationCount = std::uint32_t(shape.size());
        for (std::size_t s = 0; s < shape.size(); ++s) {
            const auto property = std::uint32_t(shape[s][0]);
            const auto transform = clipTransform(property);
            std::vector<CityAnimationKey> keys;
            std::vector<std::uint32_t> valueBits;
            for (std::size_t k = 0; k < times[s].size(); ++k) {
                keys.push_back({times[s][k], clipValue(transform, s, k)});
                for (std::size_t lane = 0; lane < clipLanes(transform); ++lane)
                    valueBits.push_back(bits(keys.back().value[lane]));
            }
            library->tracks.push_back({std::uint32_t(s), "source", "n" + std::to_string(s), transform,
                                       std::uint32_t(shape[s][1]), 0, 1, CityAnimationKeys(std::move(keys)), property});
            if (json && cache == 0) {
                *json << (s ? "," : "") << "{\"property\":" << property << ",\"selector\":" << shape[s][1]
                      << ",\"times\":";
                clipJsonList(*json, times[s]);
                *json << ",\"values\":";
                clipJsonList(*json, valueBits);
                *json << '}';
            }
        }
        library->clips.push_back({"all", 100, {}, CityAnimationSource{0, 0, 100}});
        const auto rows = detachedWrapRows(900, {50, 99, 100, 150, 349, 350, 599, 600, 650, 1000, 1150, 1801});
        if (json && cache == 0) {
            *json << "],\"caches\":[0,5],\"rows\":";
            detachedJsonRows(*json, rows);
        }
        const auto profile = detachedProfile(library, rows);
        words.insert(words.end(), profile.begin(), profile.end());
    }
    if (json) {
        *json << ",\"out\":";
        clipJsonList(*json, words);
        *json << '}';
    }
    return words;
}
// anim_ingame.bdae, Character's library: every clip at the times Character::updateAnimation hands the
// animator (start, start + length / 2, start + length - 1), then the wrap rows.
std::vector<std::uint32_t> detachedRetail(const std::filesystem::path &directory, std::ostream *json) {
    ResourceFileSystem files(directory);
    const auto library = std::make_shared<const CityAnimationLibrary>(loadCityAnimationLibrary(files, "./anim_ingame.bdae"));
    require(library->tracks.size() == 24 && library->clips.size() == 213, "anim_ingame.bdae library inventory");
    std::vector<DetachedRow> rows;
    for (const auto &clip : library->clips) {
        const auto start = clip.source->startMs, length = clip.source->endMs - clip.source->startMs;
        for (const auto time : {start, start + length / 2, start + length - 1})
            rows.push_back({std::uint32_t(time), 0, 1.f});
    }
    const auto wrap = detachedWrapRows(259066, {259065, 259066 + 241167});
    rows.insert(rows.end(), wrap.begin(), wrap.end());
    if (json) {
        *json << ",\"detachedRetail\":{\"rows\":";
        detachedJsonRows(*json, rows);
    }
    const auto words = detachedProfile(library, rows);
    require(words.front() == 259066, "anim_ingame.bdae period");
    if (json) {
        *json << ",\"out\":";
        clipJsonList(*json, words);
        *json << '}';
    }
    return words;
}

// OG-389: the global actor animation library has one decoded owner per load / session.
// CountingFiles counts every open of any spelling of anim_ingame.bdae, so a consumer that decodes it
// again (loadCityAnimationLibrary / a private loader) is a second open pair and fails the count.
class CountingFiles final : public FileSystemBase {
  public:
    explicit CountingFiles(FileSystemBase &base) : base(base) {}
    const char *getRootPath() const override { return base.getRootPath(); }
    const char *getResourcesPath() const override { return base.getResourcesPath(); }
    const char *getSaveFilesPath() const override { return base.getSaveFilesPath(); }
    void closeFile(IFileStream *&file) override { base.closeFile(file); }
    IFileStream *openFile(const char *name) override { return base.openFile(name); }
    IFileStream *openResource(const char *name) override {
        if (std::filesystem::path(name).filename() == "anim_ingame.bdae")
            ++actorLibraryOpens;
        ++opens[std::filesystem::path(name).filename().string()]; // OG-393: every file, by file name
        return base.openResource(name);
    }
    IFileStream *openSavefile(const char *name) override { return base.openSavefile(name); }
    int opened(const std::string &name) const {
        const auto found = opens.find(std::filesystem::path(name).filename().string());
        return found == opens.end() ? 0 : found->second;
    }
    int actorLibraryOpens = 0;
    std::map<std::string, int> opens;

  private:
    FileSystemBase &base;
};

// Every channel of `clip` is the owner's own track array (no second decoded copy).
void sharesLibraryKeys(const CityAnimationClip &clip, const CityAnimationLibrary &library, const std::string &what) {
    require(!clip.channels.empty(), what + ": a clip with channels");
    for (const auto &channel : clip.channels) {
        const auto track = std::find_if(library.tracks.begin(), library.tracks.end(), [&](const auto &entry) {
            return !entry.keys.empty() && !channel.keys.empty() && &entry.keys[0] == &channel.keys[0];
        });
        require(track != library.tracks.end(), what + ": channel " + channel.target +
                                                   " holds keys that are not the shared library's");
    }
}

// The clip `name` of the library, its tracks bound to the nodes of `model`.
CityAnimationClip boundClip(const CityAnimationLibrary &library, const CityScene &model, const std::string &name) {
    const auto found = std::find_if(library.clips.begin(), library.clips.end(),
                                    [&](const auto &clip) { return clip.name == name; });
    require(found != library.clips.end(), library.path + " has no clip " + name);
    return cutRetailAnimationClip(library, &model, std::uint32_t(found - library.clips.begin()), name, false);
}

// Synthetic: a missing library stops where the consumer requires it, with the loader's message, and is
// never cached as a decoded library.
void sharedLibraryFailure() {
    ResourceFileSystem empty(std::filesystem::temp_directory_path() / "og389-no-such-resources");
    CountingFiles files(empty);
    RetailColladaAnimatorDatabase database(files);
    require(!database.library(retailActorAnimationResource), "A missing resource is NULL (CResFileManager::load)");
    bool stopped = false;
    try {
        RetailActorAnimationGlobals globals(database);
    } catch (const std::runtime_error &error) {
        stopped = std::string(error.what()) == "Missing city asset ./anim_ingame.bdae";
    }
    require(stopped, "The Character globals stop on a missing anim_ingame.bdae with the loader's error");
}

// Retail: the readers of the session over one owner: the Character globals, one animator per Character as
// Character::bindAnimation constructs it, and the clips of the Player, of every SpawnPoint pedestrian and of the car
// seats. anim_ingame.bdae is opened for exactly one decode (the owner's open check and its read), and every reader holds
// the same library instance / key arrays.
void sharedActorLibrary(const std::filesystem::path &directory) {
    ResourceFileSystem disk(directory);
    CountingFiles files(disk);
    RetailColladaAnimatorDatabase database(files);
    const auto city = loadCityAssets(files);
    RetailActorAnimationGlobals globals(database);
    const auto &library = database.require(retailActorAnimationResource);
    require(globals.library() == library && database.library(retailActorAnimationResource) == library,
            "The Character globals hold the owner's library instance");
    // Every channel of the clip that the reader cuts shares the owner's keys, and the clip moves a node of the model.
    const auto shares = [&](const CityScene &model, const char *name) {
        const auto clip = boundClip(*database.require(retailActorAnimationResource), model, name);
        sharesLibraryKeys(clip, *library, model.path + " " + name);
        require(std::any_of(clip.channels.begin(), clip.channels.end(),
                            [](const CityAnimationChannel &channel) { return channel.node.has_value(); }),
                model.path + " " + name + ": no channel is bound to the model");
    };
    const auto character = [&](const std::string &name) {
        const auto animator = database.constructAnimator(retailActorAnimationResource);
        require(animator && &animator->source() == library.get(), name + ": its animator plays the owner's library");
    };
    const auto player = loadCityScene(files, "./char_pthug.bdae");
    character("Player");
    for (const char *name : {"move_walk", "move_run"})
        shares(player, name);
    size_t pedestrians = 0, cars = 0;
    for (const auto &[id, definition] : city.spawnMetatypes) {
        if (definition.objectType == 5) {
            const auto model = loadCityScene(files, definition.model);
            character(definition.name);
            shares(model, "move_idle");
            shares(model, "move_walk");
            ++pedestrians;
        } else if (definition.objectType == 3) {
            // The Player's clips for this car: Vehicle::isLowVehicle over the Car text +108.
            const auto vehicle = readCityVehicleDefinition(city.metatypes.records.at(id));
            const bool low = retailVehicleEnterAnimIsLow(vehicle.textFields.at(108));
            shares(player, low ? "car_seated_idle_low" : "car_seated_idle_hi");
            shares(player, low ? "car_enter_car_low_left" : "car_enter_car_hi_left");
            shares(player, low ? "car_enter_car_low_right" : "car_enter_car_hi_right");
            ++cars;
        }
    }
    require(pedestrians > 0 && cars > 0, "SpawnPoint pedestrians and cars");
    for (const auto &clip : globals.catalog().clips())
        for (const auto &channel : clip.channels)
            require(std::any_of(library->tracks.begin(), library->tracks.end(),
                                [&](const auto &track) { return &track.keys[0] == &channel.keys[0]; }),
                    "Character catalogue clip " + clip.name + " shares the owner's keys");
    require(files.actorLibraryOpens == 2,
            "anim_ingame.bdae decoded once for the Character globals, the Player, the pedestrians and the car seats (opens: " +
                std::to_string(files.actorLibraryOpens) + ")");
    // A checkpoint's and a highlight's clip and animator (Highlights.array: LevelObject::showHighlight's car arrow) come
    // from the same owner's one library per scene.
    for (const char *path : {"./checkpoint_arrow.bdae", "./target_car.bdae"}) {
        const auto scene = loadCityScene(files, path);
        const auto before = files.opened(path);
        const auto clip = boundClip(*database.require(path), scene, "AUTO_SceneAnims_Range");
        const auto sceneLibrary = database.library(path);
        const auto animator = database.constructAnimator(path);
        require(sceneLibrary != nullptr && animator && &animator->source() == sceneLibrary.get(),
                std::string(path) + ": the clip and the animator read the owner's library");
        require(files.opened(path) == before + 2, std::string(path) + ": one library decode");
        sharesLibraryKeys(clip, *sceneLibrary, path);
    }
    std::cout << "OG-389 shared anim_ingame.bdae: 1 decode for the Player, " << pedestrians << " pedestrians, " << cars
              << " cars and " << globals.catalog().clips().size() << " catalogue clips\n";
}

// OG-393 (synthetic): the owner of the door and effect libraries stops on a missing resource with the
// loader's message, and a missing name is never held as a decoded library.
void sharedVehicleLibraryFailure() {
    ResourceFileSystem empty(std::filesystem::temp_directory_path() / "og393-no-such-resources");
    CountingFiles files(empty);
    RetailColladaAnimatorDatabase database(files);
    const auto stops = [](const std::function<void()> &load, const std::string &message) {
        try {
            load();
        } catch (const std::runtime_error &error) {
            return std::string(error.what()) == message;
        }
        return false;
    };
    require(stops([&] { (void)database.require("./car_door.bdae"); }, "Missing city asset ./car_door.bdae"),
            "A missing door library stops with the loader's error");
    require(stops([&] { (void)database.require("./p_smoke_00.bdae"); }, "Missing city asset ./p_smoke_00.bdae"),
            "A missing effect library stops with the loader's error");
    require(!database.library("./car_door.bdae") && !database.library("./p_smoke_00.bdae"),
            "A missing resource stays NULL (CResFileManager::load)");
}

// OG-393 (retail): the car door libraries (Car text +132 / +172, Vehicle::Load's constructAnimator(name))
// and the vehicle effect scenes' libraries (constructScene(name) over the same CResFileManager::load) are
// decoded once per name by the load's owner, however many vehicle records / effect readers name them.
void sharedVehicleLibraries(const std::filesystem::path &directory) {
    ResourceFileSystem disk(directory);
    CountingFiles files(disk);
    RetailColladaAnimatorDatabase database(files);
    const auto city = loadCityAssets(files);
    // Every door library name the load's vehicle records can give: placed vehicles and Car metatypes.
    std::set<std::string> doorPaths;
    std::map<std::uint8_t, std::array<std::string, 2>> spawnDoors;
    const auto doors = [](const CityVehicleDefinition &vehicle) {
        return std::array<std::string, 2>{vehicle.textFields.at(132), vehicle.textFields.at(172)};
    };
    for (const auto &district : city.districts)
        for (const auto &vehicle : district.vehicles)
            for (const auto &path : doors(vehicle))
                if (!path.empty())
                    doorPaths.insert(path);
    for (const auto &[id, definition] : city.spawnMetatypes)
        if (definition.objectType == 3 && id < city.metatypes.records.size()) {
            spawnDoors[id] = doors(readCityVehicleDefinition(city.metatypes.records[id]));
            for (const auto &path : spawnDoors[id])
                if (!path.empty())
                    doorPaths.insert(path);
        }
    // No door library is opened by anything else of the load (it is not a scene or texture name).
    for (const auto &path : doorPaths)
        require(files.opened(path) == 0, "Door library " + path + " is not opened before the vehicles load");
    // Every vehicle record reads its door clips from the owner and binds them to its own model.
    size_t doorReaders = 0, placedDoorClips = 0;
    std::map<std::string, CityScene> models;
    const auto readDoors = [&](const std::string &name, const std::string &model, const std::array<std::string, 2> &paths) {
        size_t read = 0;
        for (const auto &path : paths) {
            if (path.empty())
                continue;
            auto clips = cityAnimationCatalog(*database.require(path));
            const auto library = database.library(path);
            require(library != nullptr && files.opened(path) == 2,
                    "Door library " + path + " decoded once by the load's owner (opens: " +
                        std::to_string(files.opened(path)) + ")");
            const auto [scene, inserted] = models.try_emplace(model);
            if (inserted)
                scene->second = loadCityScene(files, model);
            bindCityAnimationTracks(clips, scene->second);
            require(!clips.empty() && clips.size() == library->clips.size(),
                    name + ": not every clip of door library " + path);
            for (const auto &clip : clips)
                sharesLibraryKeys(clip, *library, name + " door " + clip.name);
            read += clips.size();
            ++doorReaders;
        }
        return read;
    };
    size_t cars = 0;
    for (const auto &[id, paths] : spawnDoors) {
        const auto &definition = city.spawnMetatypes.at(id);
        readDoors(definition.name, definition.model, paths);
        ++cars;
    }
    for (const auto &district : city.districts)
        for (const auto &vehicle : district.vehicles)
            placedDoorClips += readDoors(vehicle.name, vehicle.model, doors(vehicle));
    require(cars > 0 && placedDoorClips > 0 && !doorPaths.empty() && doorReaders > doorPaths.size(),
            "The load's door readers outnumber its door libraries");
    for (const auto &path : doorPaths)
        require(files.opened(path) == 2, "Door library " + path + " decoded once for every vehicle");
    // The renderer's three vehicle effect scenes (prepareVehicleEffects): their clips come from the owner,
    // and a second reader of the same scene (another pooled instance) decodes nothing again.
    size_t effectChannels = 0;
    for (const char *name : {"./p_smoke_00.bdae", "./p_fire_00.bdae", "./p_explosion_00.bdae"}) {
        require(files.opened(name) == 0, std::string(name) + " is not opened before the effects load");
        const auto scene = loadCityScene(files, name);
        const auto first = cutRetailAnimationClip(*database.require(name), &scene, 0, "AUTO_SceneAnims_Range", true);
        const auto second = cutRetailAnimationClip(*database.require(name), &scene, 0, "AUTO_SceneAnims_Range", true);
        require(files.opened(name) == 3, std::string(name) + ": one scene read and one library decode (opens: " +
                                             std::to_string(files.opened(name)) + ")");
        const auto library = database.library(name);
        require(library != nullptr && library == database.require(name) && files.opened(name) == 3,
                std::string(name) + ": the owner holds one library");
        // A clip of only material color / non-clip tracks has no channels to compare; at least one effect has.
        require(first.source && second.source && first.source->index == second.source->index &&
                    first.channels.size() == second.channels.size(),
                std::string(name) + ": both readers cut the same clip");
        if (!first.channels.empty()) {
            sharesLibraryKeys(first, *library, std::string(name) + " effect clip");
            sharesLibraryKeys(second, *library, std::string(name) + " second effect clip");
        }
        effectChannels += first.channels.size();
        std::cout << name << ": " << first.channels.size() << " clip channels\n";
    }
    require(effectChannels > 0, "The effect clips have channels cut from the owner's libraries");
    std::cout << "OG-393 shared vehicle libraries: " << doorPaths.size() << " door libraries decoded once for "
              << doorReaders << " door readers (" << cars << " spawn cars, " << placedDoorClips
              << " door clips of the placed vehicles); 3 effect libraries decoded once\n";
}
} // namespace

// OG-538 / OG-589: every retail scene's clips through CityAssets (cityAnimationCatalog -> readClipIndexed ->
// cutRetailAnimationClip): each clip holds every library track but the material colour ones, in library order,
// as the original animator binds them (constructAnimator() 0x297c51 adds every non-NULL track). The scenes
// holding tracks beyond the four transform classes (CVisibility / CPositionX / CPositionY / CFloat) are
// enumerated (port/build/reviews/OG-538/arm/audit_out.txt is the same census over the raw SChannel words), and
// each of their kept tracks binds to a node of the scene's own model.
void clipCutCensus(const std::filesystem::path &directory) {
    ResourceFileSystem files(directory);
    std::vector<std::string> names;
    for (const auto &entry : std::filesystem::directory_iterator(directory))
        if (entry.is_regular_file() && entry.path().extension() == ".bdae")
            names.push_back(entry.path().filename().string());
    std::sort(names.begin(), names.end());
    require(names.size() == 359, "OG-538: the 359 retail .bdae scenes");
    std::map<CityAnimationTransform, size_t> added;
    std::map<std::string, size_t> scenes;
    size_t clips = 0, kept = 0;
    for (const auto &name : names) {
        const auto path = "./" + name;
        const auto library = loadCityAnimationLibrary(files, path);
        if (library.clips.empty())
            continue;
        const auto catalog = cityAnimationCatalog(library);
        require(catalog.size() == library.clips.size(), "OG-589: " + name + " one catalogue clip per library clip");
        for (std::uint32_t i = 0; i < library.clips.size(); ++i) {
            const auto &cut = catalog[i];
            const auto &range = *library.clips[i].source;
            require(cut.durationMs == static_cast<uint32_t>(std::int64_t(range.endMs) - range.startMs) && cut.source &&
                        cut.source->startMs == range.startMs,
                    "OG-538: " + name + " clip range");
            size_t next = 0;
            for (const auto &track : library.tracks) {
                if (track.transform == CityAnimationTransform::materialColor)
                    continue; // CityAnimationLibraryTrack::color is its one carrier
                require(next < cut.channels.size(), "OG-589: " + name + " drops the track " + track.target);
                const auto &channel = cut.channels[next++];
                require(channel.transform == track.transform && channel.target == track.target && !channel.node &&
                            &channel.keys[0] == &track.keys[0] && channel.clipStartMs == range.startMs &&
                            channel.interpolationSelector == track.interpolationSelector,
                        "OG-589: " + name + " channel differs from the library track " + track.target);
                switch (channel.transform) {
                case CityAnimationTransform::translation:
                case CityAnimationTransform::translationZ:
                case CityAnimationTransform::rotation:
                case CityAnimationTransform::scale: break;
                default:
                    ++added[channel.transform];
                    ++scenes[name];
                }
            }
            require(next == cut.channels.size(), "OG-589: " + name + " holds a channel of no library track");
            ++clips;
            kept += cut.channels.size();
        }
    }
    for (const auto &[name, count] : scenes) {
        // The model the animator binds binds every kept track (node name, or the node holding the emitter):
        // the scene's own for the pool scenes; anim_car_explode's animator (constructAnimator
        // ("./anim_car_explode.bdae"), OG-511) binds over a car's Vehicle scene, here the police car's.
        const auto library = loadCityAnimationLibrary(files, "./" + name);
        const auto model = loadCityScene(files, name == "anim_car_explode.bdae" ? "./car_cop.bdae" : "./" + name);
        const auto tracks = static_cast<size_t>(std::count_if(library.tracks.begin(), library.tracks.end(), [](const auto &t) {
            return retailAnimationClipKeeps(t.transform);
        }));
        for (std::uint32_t i = 0; i < library.clips.size(); ++i) {
            const auto cut = cutRetailAnimationClip(library, &model, i, library.clips[i].name, true);
            if (cut.channels.size() != tracks) {
                std::string unbound;
                for (const auto &track : library.tracks)
                    if (retailAnimationClipKeeps(track.transform) &&
                        std::none_of(cut.channels.begin(), cut.channels.end(),
                                     [&](const auto &channel) { return &channel.keys[0] == &track.keys[0]; }))
                        unbound += " " + track.target;
                throw std::runtime_error("OG-538: " + name + " leaves tracks unbound:" + unbound);
            }
            for (const auto &channel : cut.channels)
                require(channel.node.has_value(), "OG-538: " + name + " channel without a node");
            // OG-589: the catalogue clip rebound to the model has the nodes of the clip cut with it.
            auto rebound = cityAnimationCatalog(library);
            bindCityAnimationTracks(rebound, model);
            require(rebound[i].channels.size() == cut.channels.size(), "OG-589: " + name + " rebound channel count");
            for (size_t c = 0; c < cut.channels.size(); ++c)
                require(rebound[i].channels[c].node == cut.channels[c].node,
                        "OG-589: " + name + " rebinds " + cut.channels[c].target + " to another node");
        }
        std::cout << "OG-538 " << name << ": " << count << " channels beyond the four transform classes\n";
    }
    std::cout << "OG-538 clip census: " << clips << " clips, " << kept << " channels; added CVisibility "
              << added[CityAnimationTransform::visibility] << ", CPositionX "
              << added[CityAnimationTransform::translationX] << ", CPositionY "
              << added[CityAnimationTransform::translationY] << ", CFloat "
              << added[CityAnimationTransform::emitterParameter] << " over " << scenes.size() << " scenes\n";
    require(added[CityAnimationTransform::visibility] == 10 &&
                added[CityAnimationTransform::translationX] == 1 && added[CityAnimationTransform::translationY] == 0 &&
                added[CityAnimationTransform::emitterParameter] == 10 && scenes.size() == 9,
            "OG-538: the census of the tracks beyond the four transform classes");
    // OG-589: cop_lights.bdae's two CVisibility tracks are in the catalog as in the library that RetailColladaAnimator binds.
    const auto copLibrary = loadCityAnimationLibrary(files, "./cop_lights.bdae");
    const auto visibilityChannels = [](const CityAnimationClip &clip) {
        return std::count_if(clip.channels.begin(), clip.channels.end(), [](const CityAnimationChannel &channel) {
            return channel.transform == CityAnimationTransform::visibility;
        });
    };
    require(visibilityChannels(cityAnimationCatalog(copLibrary).at(0)) == 2,
            "OG-589: cop_lights.bdae's CVisibility tracks are in the catalog's clip");
    // The only other scene with CVisibility tracks is anim_car_explode.bdae, and the clips of the vehicle effects keep every
    // channel when they are bound to their scenes.
    require(scenes["cop_lights.bdae"] == 2 && scenes["anim_car_explode.bdae"] == 8,
            "OG-589: the CVisibility tracks are cop_lights.bdae's and anim_car_explode.bdae's");
    for (const char *path : {"./p_smoke_00.bdae", "./p_fire_00.bdae", "./p_explosion_00.bdae"}) {
        const auto effectLibrary = loadCityAnimationLibrary(files, path);
        const auto expected = cityAnimationCatalog(effectLibrary).at(0).channels.size();
        const auto scene = loadCityScene(files, path);
        const auto effect = cutRetailAnimationClip(effectLibrary, &scene, 0, effectLibrary.clips.at(0).name, true);
        require(expected > 0 && effect.channels.size() == expected,
                std::string("OG-589: the effect clip of ") + path + " loses a channel of the cut");
    }
}

int main(int argc, char **argv) {
    try {
        std::string assetsDir, dump, clipDump;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--assets" && i + 1 < argc)
                assetsDir = argv[++i];
            else if (arg == "--dump" && i + 1 < argc)
                dump = argv[++i];
            else if (arg == "--clip-dump" && i + 1 < argc)
                clipDump = argv[++i];
            else
                throw std::invalid_argument(
                    "usage: retail_collada_animator_test [--assets <dir> [--dump <file>]] [--clip-dump <file>]");
        }
        synthetic();
        sharedLibraryFailure(); // OG-389
        sharedVehicleLibraryFailure(); // OG-393
        if (!assetsDir.empty()) {
            assets(assetsDir, dump);
            sharedActorLibrary(assetsDir); // OG-389
            sharedVehicleLibraries(assetsDir); // OG-393
            clipCutCensus(assetsDir); // OG-538
        }
        // OG-379: the clip sampling corpora (the dump is og379_clip.py's input; written before the
        // digest checks so a mismatch can be replayed).
        std::ostringstream clipJson;
        std::ostream *json = clipDump.empty() ? nullptr : &clipJson;
        const auto writeClipJson = [&] {
            if (!json)
                return;
            std::ofstream out(clipDump, std::ios::binary);
            out << clipJson.str() << '}';
            require(bool(out), "Could not write " + clipDump);
        };
        const auto syntheticClip = clipSynthetic(json);
        const auto selectorClip = clipSelector(json); // OG-386
        const auto detachedSyntheticClip = detachedSynthetic(json);
        std::vector<std::uint32_t> retailClip, detachedRetailClip;
        if (!assetsDir.empty()) {
            retailClip = clipRetail(assetsDir, json);
            detachedRetailClip = detachedRetail(assetsDir, json);
        }
        writeClipJson();
        clipCheck("syntheticClip", syntheticClip);
        clipCheck("selectorClip", selectorClip);
        clipCheck("detachedSynthetic", detachedSyntheticClip);
        if (!assetsDir.empty()) {
            clipCheck("retailClip", retailClip);
            clipCheck("detachedRetail", detachedRetailClip);
        }
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "retail_collada_animator_test: " << error.what() << '\n';
        return 1;
    }
}
