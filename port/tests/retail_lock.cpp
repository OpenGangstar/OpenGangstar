// OG-187: Lock.cpp (retail_lock.h) and the K03 lock / targeting hosts (world_host_targets.h).
//
//   retail_lock_test                    synthetic checks (NPC::notifyTargeted against the
//                                       original-execution trace, host contracts)
//   retail_lock_test --assets <dir>     also builds the real Lock over ./sfx_lock.bdae and replays
//                                       the original-execution trace of
//                                       port/build/og187/og187_lock.py (Lock::Lock 0x2fd079,
//                                       getInstance 0x2fd1cd, setTarget 0x2fd205, clean 0x2fd055)
//                                       stored in retail_lock_original.inc.
#include "retail_lock.h"
#include "world_host_targets.h"

#include "filesystem.h"
#include "retail_actor_graph.h"
#include "retail_actor_material.h"
#include "retail_actor_resource.h"
#include "retail_actor_scene.h"
#include "retail_ai.h"
#include "retail_billboard.h"
#include "retail_character.h"
#include "retail_collada_animator.h"
#include "retail_actor_scene_draw.h"
#include "retail_events.h"
#include "retail_material_renderer.h"
#include "retail_npc.h"
#include "retail_random_position.h"
#include "retail_timeline.h"
#include "retail_weapon_manager.h"
#include "world_session_strict_hosts.h"

#include <cstdio>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
#include "retail_lock_original.inc"
#include "retail_lock_render_original.inc"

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

std::vector<std::string> original(const std::string &prefix) {
    std::vector<std::string> out;
    for (const char *line : og187OriginalTrace)
        if (std::string(line).rfind(prefix, 0) == 0)
            out.emplace_back(line);
    return out;
}
bool isCall(const std::string &line) { return line.find(": ") != std::string::npos; }

// ---- owners a LevelObject world needs (test-owned, no behaviour of their own)
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override { std::terminate(); }
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override {
        throw std::logic_error("no metatype factory in this test");
    }
};
struct Clock final : RetailScenePoolTimer {
    std::uint32_t value = 0;
    // OG-347: scripted getRealTime values (consumed in order before `value`), each read logged.
    std::vector<std::uint32_t> scripted;
    std::vector<std::string> *log = nullptr;
    std::uint32_t getRealTime() override {
        if (log)
            log->push_back("getRealTime");
        if (scripted.empty())
            return value;
        const auto next = scripted.front();
        scripted.erase(scripted.begin());
        return next;
    }
};
struct NoCharacters final : RetailCharacterHost {
    RetailCharacter *player() override { return nullptr; }
    bool inCinematic() override { throw std::logic_error("unused"); }
    void playSound(std::int32_t) override { throw std::logic_error("unused"); }
    void activateLockBillboard() override { throw std::logic_error("unused"); }
    void recordDeath(RetailCharacter &) override { throw std::logic_error("unused"); }
    void raiseNpcEvent(std::int32_t, RetailCharacter &) override { throw std::logic_error("unused"); }
    void raisePlayerEvent(std::int32_t) override { throw std::logic_error("unused"); }
    void showBloodPuddle(RetailCharacter &, const RetailActorHeadingPoint &) override { throw std::logic_error("unused"); }
    void reloadRocket(RetailWeapon &) override { throw std::logic_error("unused"); }
};

class TestObject final : public RetailLevelObject {
  public:
    TestObject(RetailLevelObjectWorld &world, std::uint8_t metatype, std::shared_ptr<RetailActorScene> scene)
        : RetailLevelObject(world) {
        storeObjectType(metatype);
        if (scene)
            storeSceneNode(std::move(scene));
    }
};

// A Weapon whose Load scalar copy is the only state notifyTargeted reads (type +0x34).
struct WeaponSelf final : RetailWeaponSelf {
    RetailWeaponNode sceneNode() override { return nullptr; }
    std::uint32_t flags4() override { return 0; }
    RetailLevelObject *levelObject() override { return nullptr; }
};
#define UNUSED_WEAPON_HOST(sig) sig override { throw std::logic_error("unused weapon host call"); }
struct WeaponHost final : RetailWeaponHost {
    UNUSED_WEAPON_HOST(std::uint32_t realTime())
    UNUSED_WEAPON_HOST(void playSound(std::int32_t))
    UNUSED_WEAPON_HOST(void recordWeapon(std::int32_t, bool))
    UNUSED_WEAPON_HOST(void toggleWeaponSelector(bool))
    UNUSED_WEAPON_HOST(void launchRocket(RetailLevelObject *, const RetailWeaponPoint &))
    UNUSED_WEAPON_HOST(void playBulletTrace(const RetailWeaponPoint &, const RetailWeaponPoint &, bool,
                                            const RetailWeaponPoint &))
    UNUSED_WEAPON_HOST(RetailWeaponPoint muzzleOrigin(RetailWeaponNode))
    UNUSED_WEAPON_HOST(void setPhotoTaken())
    UNUSED_WEAPON_HOST(void setVisible(RetailWeaponNode, bool))
    UNUSED_WEAPON_HOST(void addChild(RetailWeaponNode, RetailWeaponNode))
    UNUSED_WEAPON_HOST(void removeAll(RetailWeaponNode))
    UNUSED_WEAPON_HOST(void remove(RetailWeaponNode))
    UNUSED_WEAPON_HOST(void updateAbsolutePosition(RetailWeaponNode, bool))
    UNUSED_WEAPON_HOST(void drop(RetailWeaponNode))
    UNUSED_WEAPON_HOST(RetailWeaponNode sceneNodeFromUid(RetailWeaponNode, std::string_view))
    UNUSED_WEAPON_HOST(std::optional<RetailWeaponTimeline> firstTimeline(RetailWeaponNode))
    UNUSED_WEAPON_HOST(void setLoop(RetailWeaponTimeline, bool))
    UNUSED_WEAPON_HOST(void jumpToStart(RetailWeaponTimeline))
    UNUSED_WEAPON_HOST(void jumpToEnd(RetailWeaponTimeline))
    UNUSED_WEAPON_HOST(void setFlashCallback(RetailWeaponTimeline, RetailWeaponNode))
    UNUSED_WEAPON_HOST(RetailWeaponNode constructFlash(const std::string &))
    UNUSED_WEAPON_HOST(RetailWeaponNode constructSecondary(const std::string &))
    UNUSED_WEAPON_HOST(void setMaterialFlag(RetailWeaponNode, std::uint32_t, bool))
    UNUSED_WEAPON_HOST(void addToRoot(RetailWeaponNode))
};
struct WeaponObjects final : RetailWeaponObjects {
    UNUSED_WEAPON_HOST(RetailWeaponState *createWeapon(std::int32_t))
    UNUSED_WEAPON_HOST(RetailLevelObject *createRocket())
    UNUSED_WEAPON_HOST(void addGameObjectOfType(RetailLevelObject *))
    UNUSED_WEAPON_HOST(void destroyWeapon(RetailWeaponState &))
};
#undef UNUSED_WEAPON_HOST

struct EvNpcLog final : RetailEventReceiver {
    std::vector<std::string> lines;
    std::map<const RetailLevelObject *, std::string> names;
    void onEvent(const RetailEvent &event, RetailEventManager &) override {
        const auto *npc = dynamic_cast<const RetailAiEvent *>(&event);
        require(npc != nullptr, "EvNPC is a RetailAiEvent");
        lines.push_back("raise EventManager vt=EvNPC id=" + std::to_string(event.eventId()) +
                        " value=" + std::to_string(npc->value()) + " npc=" + names.at(npc->subject()));
    }
};

struct World {
    Clock clock;
    RetailActorGraph graph;
    RetailScenePoolManager pools{graph, clock};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    NoCharacters characters;
    std::unique_ptr<RetailLockInstance> locks;
    std::unique_ptr<RetailWorldLevelObjectTargets> targets;
    std::unique_ptr<RetailLevelObjectWorld> level;
    World() { tables.setup(); }
    void bind(const RetailLockWorld &lockWorld) {
        locks = std::make_unique<RetailLockInstance>(lockWorld);
        targets = std::make_unique<RetailWorldLevelObjectTargets>(
            characters, *locks, graph, []() -> const RetailLevelObjectHighlights * { return nullptr; });
        level = std::make_unique<RetailLevelObjectWorld>(
            RetailLevelObjectWorld{tables, metatypes, gom, pools, graph, *targets, *targets});
    }
};

// ---- NPC::notifyTargeted against the original execution
void notifyTargeted() {
    World world;
    ResourceFileSystem files(std::filesystem::temp_directory_path()); // nothing is read
    RetailColladaAnimatorDatabase animators(files);
    world.bind({files, animators, world.graph, world.clock, world.tables});
    auto npc = std::make_shared<TestObject>(*world.level, 1, nullptr);
    auto player = std::make_shared<TestObject>(*world.level, 2, nullptr);
    RetailEventManager events;
    EvNpcLog log;
    log.names[npc.get()] = "targetNpc";
    events.attach(16, &log);
    events.refresh();
    WeaponSelf self;
    WeaponHost host;
    WeaponObjects objects;
    std::vector<std::string> native;
    for (int targeted = 0; targeted < 2; ++targeted)
        for (int type = 0; type < 10; ++type) {
            RetailWeaponState weapon(self, host, objects);
            CityWeaponMetatype record{};
            record.weaponType = type;
            weapon.loadScalars(record);
            RetailLevelObject *field = nullptr;
            const std::string tag =
                "notifyTargeted(" + std::to_string(targeted) + ") weaponType=" + std::to_string(type);
            native.push_back(tag + ": getCurrentWeapon WeaponManager");
            retailNpcNotifyTargeted(*npc, targeted != 0, player.get(), &weapon, events,
                                    [&](RetailLevelObject *value) {
                                        require(log.lines.empty(), "NPC +312 is stored before the raise");
                                        field = value;
                                    });
            for (auto &line : log.lines)
                native.push_back(tag + ": " + line);
            log.lines.clear();
            native.push_back(tag + ": ~EvNPC");
            native.push_back(tag + " npc+312=" + (field == player.get() ? "playerCharacter" : field ? "?" : "0"));
        }
    const auto expected = original("notifyTargeted(");
    require(native == expected, "NPC::notifyTargeted differs from the original execution");
    // The untargeted branch never dereferences the weapon; the targeted one does.
    retailNpcNotifyTargeted(*npc, false, player.get(), nullptr, events, [](RetailLevelObject *) {
        throw std::logic_error("untargeted stores nothing");
    });
    require(log.lines.size() == 1 && log.lines[0].find("value=4") != std::string::npos, "untargeted NULL weapon");
    require(rejects([&] { retailNpcNotifyTargeted(*npc, true, player.get(), nullptr, events, [](RetailLevelObject *) {}); }),
            "targeted NULL weapon is the original NULL dereference");
    std::cout << "NPC::notifyTargeted: " << expected.size() << " original lines equal\n";

    // Host contracts that need no resources.
    require(rejects([&] { world.targets->player(); }), "GetPlayer() NULL is dereferenced (throws)");
    require(world.locks->current() == nullptr, "s_lock starts NULL");
}

// ---- the real Lock over ./sfx_lock.bdae
struct Names {
    std::map<const void *, std::string> map;
    std::string operator()(const void *p) const {
        if (!p)
            return "0";
        const auto found = map.find(p);
        return found == map.end() ? "unknown" : found->second;
    }
};

std::string fmt(float v) {
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%g", static_cast<double>(v));
    return buffer;
}

std::string state(const std::string &tag, RetailLockInstance &locks, const Names &names) {
    auto *lock = locks.current();
    if (!lock)
        return tag + " s_lock=0";
    auto &billboard = lock->billboard();
    auto &root = lock->billboardScene().root();
    require(root.locallyVisible() == billboard.visible(), "billboard node visibility follows setParent");
    require(billboard.parent() == reinterpret_cast<std::uintptr_t>(lock->parentNode()), "parent identity");
    char time[16];
    std::snprintf(time, sizeof time, "0x%x", lock->time());
    const auto &scale = root.scale();
    return tag + " time=" + time + " target=" + names(lock->target()) + " billboard=" +
           names(&lock->billboardScene()) + " parent=" + names(lock->parentNode()) +
           " active=" + std::to_string(billboard.active() ? 1 : 0) + " offsetZ=" + std::to_string(billboard.offsetZ()) +
           " visible=" + std::to_string(billboard.visible() ? 1 : 0) + " scale=" + fmt(scale[0]) + "," +
           fmt(scale[1]) + "," + fmt(scale[2]);
}

// The ctor's original call list, and the native effect of each statement on the real billboard.
void constructed(const std::string &tag, RetailLock &lock, World &world, const Names &names) {
    const std::string b = names(&lock.billboardScene());
    std::vector<std::string> expected{
        "new 12", "getVideoDriver", "getSceneManager", "constructScene ./sfx_lock.bdae factory=CGameBillboardFactory",
        "setLength " + b + " 1000", "setChildrenMaterialType " + b + " " + b + ".node 14",
        "setChildrenMaterialFlag " + b + " " + b + ".node 0x80 0", "setChildrenMaterialFlag " + b + " " + b + ".node 0x100 0",
        "setChildrenMaterialFlag " + b + " " + b + ".node 0x200 0", "setChildrenMaterialFlag " + b + " " + b + ".node 0x2 0",
        "getRootSceneNode", "root.addChild " + b + ".node", "drop " + b + ".refcounted", "getTimer", "getRealTime",
        "~CGameBillboardFactory stack"};
    std::vector<std::string> trace;
    for (const auto &line : original(tag + ": "))
        trace.push_back(line.substr(tag.size() + 2));
    require(trace == expected, tag + " original call list");

    auto &scene = lock.billboardScene();
    auto &root = scene.root();
    // constructScene(true) (in CGameBillboardFactory, OG-235): the resource's animator is the root's
    // only animator, with its fresh timeline.
    require(root.animatorCount() == 1 && dynamic_cast<RetailColladaAnimator *>(&root.firstAnimator()) &&
                retailFirstAnimatorTimeline(root),
            "sfx_lock.bdae constructScene(true) attaches its CSceneNodeAnimator");
    // setLength(1000): the first animator's timeline gives the length; setLoop(+0x1fd = false).
    const auto &timeline = *retailFirstAnimatorTimeline(root);
    require(lock.billboard().length() == static_cast<std::uint32_t>(timeline.currentClipLength()) &&
                !timeline.getLoop() && !lock.billboard().loops(),
            "setLength takes the timeline clip length");
    // setChildrenMaterialType(14) / setChildrenMaterialFlag(0x80, 0x100, 0x200, 0x2, false).
    std::size_t materials = 0;
    std::vector<const RetailActorSceneNode *> stack{&root};
    while (!stack.empty()) {
        const auto *node = stack.back();
        stack.pop_back();
        for (std::size_t i = 0; i < node->materialCount(); ++i, ++materials) {
            const auto &material = *node->materialOwner(i);
            // OG-234: the material's own SMaterial +4 word, the one the renderer reads.
            require(material.type() == 14 && material.current().mode == CityMaterialMode::alphaChannel,
                    "material type 14");
            if (tag == "getInstance#1")
                std::cout << "material " << material.uid() << " type " << material.type() << ", dirty 0x"
                          << std::hex << material.state().dirtyFlags << std::dec << std::endl;
            require((material.state().dirtyFlags & 1) != 0, "a changed type dirties mask 1 (decoded type 0)");
            require((material.state().flags & (0x80u | 0x100u | 0x200u | 0x2u)) == 0, "material flags cleared");
        }
        for (const auto *child : node->children())
            stack.push_back(child);
    }
    require(materials > 0, "sfx_lock.bdae has materials");
    // root->addChild then drop: the scene root edge is the only owner.
    const auto &children = world.graph.root().children();
    require(std::find(children.begin(), children.end(), &root) != children.end() && root.parent() == &world.graph.root(),
            "billboard under the scene root");
    require(world.graph.retain(root).actorScene() == &scene, "graph retains the billboard scene");
    std::cout << tag << ": billboard length " << lock.billboard().length() << ", " << materials << " materials\n";
}

// ---- OG-564: PlayerTest::_SetTarget(NULL, changeCamera) 0x301261 of an old target, against the original
// execution. Rows from scratch oracle og564_settarget.py (port/build/reviews/OG-564/arm/), which runs
// the retail ARM PlayerTest::Stop 0x301a3d (_SetTarget(NULL, false) at 0x301a68) and NPC::_arrest 0x2fd6c1
// (_SetTarget(NULL, true) at 0x2fd6de, +417 clear) with NPC::notifyTargeted 0x2fedad executed, and keeps
// what a native host observes: the EvNPC raise, CameraManager::enterMode, the Lock's last target and the
// PlayerTest words +0x108 / +353 / +354 / +355 with the old NPC's +312. PlayerTest::Respawn 0x3049e5 passes
// Stop's arguments (0x304a34 / 0x304a3a / 0x304a3c). An old category-5 target gets NPC::notifyTargeted(false)
// (0x30127a..0x30128c, 0x301302..0x30130c): EvNPC(16, 4, old) before the +0x108 store, the camera and the
// Lock, with the current weapon read but never dereferenced and +312 left as it was.
const char *const og564OriginalTrace[] = {
    "Stop old=0 mode=0 flags240=0x0 +417=0: Lock::setTarget 0",
    "Stop old=0 mode=0 flags240=0x0 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "arrest old=0 mode=0 flags240=0x0 +417=0: enterMode 0 playerCharacter 0.3 0",
    "arrest old=0 mode=0 flags240=0x0 +417=0: Lock::setTarget 0",
    "arrest old=0 mode=0 flags240=0x0 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "arrest old=0 mode=0 flags240=0x2 +417=0: Lock::setTarget 0",
    "arrest old=0 mode=0 flags240=0x2 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "Stop old=0 mode=1 flags240=0x0 +417=0: enterMode 0 playerCharacter 0.3 0",
    "Stop old=0 mode=1 flags240=0x0 +417=0: Lock::setTarget 0",
    "Stop old=0 mode=1 flags240=0x0 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "arrest old=0 mode=1 flags240=0x0 +417=0: enterMode 0 playerCharacter 0.3 0",
    "arrest old=0 mode=1 flags240=0x0 +417=0: Lock::setTarget 0",
    "arrest old=0 mode=1 flags240=0x0 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "arrest old=0 mode=1 flags240=0x2 +417=0: enterMode 0 playerCharacter 0.3 0",
    "arrest old=0 mode=1 flags240=0x2 +417=0: Lock::setTarget 0",
    "arrest old=0 mode=1 flags240=0x2 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "Stop old=npc mode=0 flags240=0x0 +417=0: raise EventManager vt=EvNPC id=16 value=4 npc=npc",
    "Stop old=npc mode=0 flags240=0x0 +417=0: Lock::setTarget 0",
    "Stop old=npc mode=0 flags240=0x0 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "arrest old=npc mode=0 flags240=0x0 +417=0: raise EventManager vt=EvNPC id=16 value=4 npc=npc",
    "arrest old=npc mode=0 flags240=0x0 +417=0: enterMode 0 playerCharacter 0.3 0",
    "arrest old=npc mode=0 flags240=0x0 +417=0: Lock::setTarget 0",
    "arrest old=npc mode=0 flags240=0x0 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "arrest old=npc mode=0 flags240=0x2 +417=0: raise EventManager vt=EvNPC id=16 value=4 npc=npc",
    "arrest old=npc mode=0 flags240=0x2 +417=0: Lock::setTarget 0",
    "arrest old=npc mode=0 flags240=0x2 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "Stop old=npc mode=1 flags240=0x0 +417=0: raise EventManager vt=EvNPC id=16 value=4 npc=npc",
    "Stop old=npc mode=1 flags240=0x0 +417=0: enterMode 0 playerCharacter 0.3 0",
    "Stop old=npc mode=1 flags240=0x0 +417=0: Lock::setTarget 0",
    "Stop old=npc mode=1 flags240=0x0 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "arrest old=npc mode=1 flags240=0x0 +417=0: raise EventManager vt=EvNPC id=16 value=4 npc=npc",
    "arrest old=npc mode=1 flags240=0x0 +417=0: enterMode 0 playerCharacter 0.3 0",
    "arrest old=npc mode=1 flags240=0x0 +417=0: Lock::setTarget 0",
    "arrest old=npc mode=1 flags240=0x0 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "arrest old=npc mode=1 flags240=0x2 +417=0: raise EventManager vt=EvNPC id=16 value=4 npc=npc",
    "arrest old=npc mode=1 flags240=0x2 +417=0: enterMode 0 playerCharacter 0.3 0",
    "arrest old=npc mode=1 flags240=0x2 +417=0: Lock::setTarget 0",
    "arrest old=npc mode=1 flags240=0x2 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "Stop old=vehicle mode=0 flags240=0x0 +417=0: Lock::setTarget 0",
    "Stop old=vehicle mode=0 flags240=0x0 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "arrest old=vehicle mode=0 flags240=0x0 +417=0: enterMode 0 playerCharacter 0.3 0",
    "arrest old=vehicle mode=0 flags240=0x0 +417=0: Lock::setTarget 0",
    "arrest old=vehicle mode=0 flags240=0x0 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "arrest old=vehicle mode=0 flags240=0x2 +417=0: Lock::setTarget 0",
    "arrest old=vehicle mode=0 flags240=0x2 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "Stop old=vehicle mode=1 flags240=0x0 +417=0: enterMode 0 playerCharacter 0.3 0",
    "Stop old=vehicle mode=1 flags240=0x0 +417=0: Lock::setTarget 0",
    "Stop old=vehicle mode=1 flags240=0x0 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "arrest old=vehicle mode=1 flags240=0x0 +417=0: enterMode 0 playerCharacter 0.3 0",
    "arrest old=vehicle mode=1 flags240=0x0 +417=0: Lock::setTarget 0",
    "arrest old=vehicle mode=1 flags240=0x0 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
    "arrest old=vehicle mode=1 flags240=0x2 +417=0: enterMode 0 playerCharacter 0.3 0",
    "arrest old=vehicle mode=1 flags240=0x2 +417=0: Lock::setTarget 0",
    "arrest old=vehicle mode=1 flags240=0x2 +417=0 = +0x108 0 +353 0 +354 0 +355 1 npc+312 sentinel",
};

struct OldTargetRandom final : RetailRandomPositionSource {
    std::int32_t lrand48() override { throw std::logic_error("_SetTarget draws no random number"); }
};

// The same calls over the production RetailWorldPlayerTargets (Stop / Respawn: _SetTarget(NULL, false);
// _arrest: _SetTarget(NULL, true)) through setRetailPlayerTarget, the shared _SetTarget body that
// RetailPlayerObject::stop / respawn and RetailWorldNpcCombat::playerClearTarget run. The old NPC is a
// native RetailNpc (notifyNpcTargeted's dynamic_cast), its EvNPC raised on the real EventManager.
void setTargetNullOldTarget(World &world, RetailLockInstance &locks, const Names &names, RetailEventManager &events, const std::shared_ptr<RetailLevelObject> &vehicle,
                            RetailLevelObject &sentinel) {
    RetailCharacterGlobals characterGlobals;
    OldTargetRandom random;
    std::int32_t context = 0; // PlayerTest context 0 (on foot): getCurrentWeapon's table index
    RetailWeaponAmmo ammo(context);
    StrictWeaponReloadSound reloadSound;
    // Application +0x50 after WeaponManager::init: NPC::notifyTargeted(false) reads getCurrentWeapon and never
    // dereferences it (the targeted branch's isGun / isProjectile are not reached).
#define UNUSED_WEAPON_HOST(sig) sig override { throw std::logic_error("unused weapon host call"); }
    // WeaponManager::init's Weapon::unlock of weapon 0 records it (AchievementManager); nothing else is reached.
    struct InitWeaponHost final : RetailWeaponHost {
        void recordWeapon(std::int32_t, bool) override {}
        void toggleWeaponSelector(bool) override {}
        UNUSED_WEAPON_HOST(std::uint32_t realTime())
        UNUSED_WEAPON_HOST(void playSound(std::int32_t))
        UNUSED_WEAPON_HOST(void launchRocket(RetailLevelObject *, const RetailWeaponPoint &))
        UNUSED_WEAPON_HOST(void playBulletTrace(const RetailWeaponPoint &, const RetailWeaponPoint &, bool,
                                                const RetailWeaponPoint &))
        UNUSED_WEAPON_HOST(RetailWeaponPoint muzzleOrigin(RetailWeaponNode))
        UNUSED_WEAPON_HOST(void setPhotoTaken())
        UNUSED_WEAPON_HOST(void setVisible(RetailWeaponNode, bool))
        UNUSED_WEAPON_HOST(void addChild(RetailWeaponNode, RetailWeaponNode))
        UNUSED_WEAPON_HOST(void removeAll(RetailWeaponNode))
        UNUSED_WEAPON_HOST(void remove(RetailWeaponNode))
        UNUSED_WEAPON_HOST(void updateAbsolutePosition(RetailWeaponNode, bool))
        UNUSED_WEAPON_HOST(void drop(RetailWeaponNode))
        UNUSED_WEAPON_HOST(RetailWeaponNode sceneNodeFromUid(RetailWeaponNode, std::string_view))
        UNUSED_WEAPON_HOST(std::optional<RetailWeaponTimeline> firstTimeline(RetailWeaponNode))
        UNUSED_WEAPON_HOST(void setLoop(RetailWeaponTimeline, bool))
        UNUSED_WEAPON_HOST(void jumpToStart(RetailWeaponTimeline))
        UNUSED_WEAPON_HOST(void jumpToEnd(RetailWeaponTimeline))
        UNUSED_WEAPON_HOST(void setFlashCallback(RetailWeaponTimeline, RetailWeaponNode))
        UNUSED_WEAPON_HOST(RetailWeaponNode constructFlash(const std::string &))
        UNUSED_WEAPON_HOST(RetailWeaponNode constructSecondary(const std::string &))
        UNUSED_WEAPON_HOST(void setMaterialFlag(RetailWeaponNode, std::uint32_t, bool))
        UNUSED_WEAPON_HOST(void addToRoot(RetailWeaponNode))
    } weaponHost;
#undef UNUSED_WEAPON_HOST
    WeaponSelf weaponSelf;
    // CreateGameObjectFromMetatype of a weapon metatype: a Weapon whose Load copied its type (the id).
    struct Objects final : RetailWeaponObjects {
        RetailWeaponSelf *self = nullptr;
        RetailWeaponHost *host = nullptr;
        std::vector<std::unique_ptr<RetailWeaponState>> owned;
        RetailWeaponState *createWeapon(std::int32_t) override {
            owned.push_back(std::make_unique<RetailWeaponState>(*self, *host, *this));
            CityWeaponMetatype record{};
            record.weaponType = static_cast<std::int32_t>(owned.size() - 1) % 10;
            owned.back()->loadScalars(record);
            return owned.back().get();
        }
        RetailLevelObject *createRocket() override { throw std::logic_error("unused"); }
        void addGameObjectOfType(RetailLevelObject *) override { throw std::logic_error("unused"); }
        void destroyWeapon(RetailWeaponState &) override {}
    } weaponObjects;
    weaponObjects.self = &weaponSelf;
    weaponObjects.host = &weaponHost;
    struct ManagerHost final : RetailWeaponManagerHost {
        void toggleWeaponSelector(bool) override {}
        std::uint32_t playerFlags240() override { throw std::logic_error("unused"); }
        bool playerVehicle() override { throw std::logic_error("unused"); }
        std::int32_t playerContextArmor(std::int32_t) override { throw std::logic_error("unused"); }
        RetailWeaponNode playerSceneNode() override { throw std::logic_error("unused"); }
        RetailWeaponNode characterSceneNode(const void *) override { throw std::logic_error("unused"); }
    } managerHost;
    RetailWeaponManager weapons(ammo, weaponObjects, weaponHost, managerHost);
    weapons.init();
    require(weapons.getCurrentWeapon() != nullptr, "WeaponManager::init leaves a current weapon");
    RetailNpcGlobals npcGlobals;
    StrictNpcHost npcHost;
    RetailCharacterWorld characterWorld{*world.level, characterGlobals, world.characters, random, ammo, reloadSound};
    RetailNpcWorld npcWorld{characterWorld, npcGlobals, npcHost};
    // Never destroyed: NPC::clean reaches the strict K17 owners, which this case does not compose.
    auto &npc = *new std::shared_ptr<RetailNpc>(std::make_shared<RetailNpc>(npcWorld));
    const auto savedCategory = world.tables.category[npc->cachedMetatype()];
    world.tables.category[npc->cachedMetatype()] = 5; // s_type[+0x24] of the old NPC

    struct LogCamera final : RetailPlayerTargetCamera {
        std::vector<std::string> *log = nullptr;
        const Names *names = nullptr;
        std::int32_t value = 0;
        std::int32_t mode() override { return value; }
        void enterMode(std::int32_t m, RetailTargetEntity &source, float transition, bool opaque) override {
            log->push_back("enterMode " + std::to_string(m) + " " + (*names)(&source) + " " + fmt(transition) + " " +
                           std::to_string(opaque ? 1 : 0));
        }
    } camera;
    struct Combat final : RetailPlayerCombatSource {
        RetailCharacterCombatContext playerCombat(RetailTargetEntity &) override {
            throw std::logic_error("_SetTarget(NULL) never goes to combat idle");
        }
    } combat;
    RetailWorldPlayerTargets playerTargets(events, weapons, camera, combat, locks);
    // PlayerTest + 4, the Character argument NPC::notifyTargeted receives (a LevelObject).
    const auto player = std::make_shared<TestObject>(*world.level, 254, nullptr);
    RetailTargetEntity &playerEntity = *player;
    Names local = names;
    local.map[&playerEntity] = "playerCharacter";
    // Each base subobject a reader names: the EvNPC / Lock LevelObject and the Character target entity.
    local.map[static_cast<RetailLevelObject *>(npc.get())] = "npc";
    local.map[static_cast<RetailTargetEntity *>(npc.get())] = "npc";
    local.map[vehicle.get()] = "vehicle";
    local.map[static_cast<RetailTargetEntity *>(vehicle.get())] = "vehicle";
    local.map[&sentinel] = "sentinel";
    RetailCharacterTarget common(playerEntity);

    // EvNPC 16: the raise comes before PlayerTest +0x108 changes and before Lock::setTarget(NULL).
    struct Receiver final : RetailEventReceiver {
        std::vector<std::string> *log = nullptr;
        const Names *names = nullptr;
        RetailCharacterTarget *common = nullptr;
        RetailLockInstance *locks = nullptr;
        void onEvent(const RetailEvent &event, RetailEventManager &) override {
            const auto *npc = dynamic_cast<const RetailAiEvent *>(&event);
            require(npc != nullptr, "EvNPC is a RetailAiEvent");
            require(common->entity().get() == npc->subject() && locks->targets(*npc->subject()),
                    "NPC::notifyTargeted(false) runs before the +0x108 store and Lock::setTarget");
            log->push_back("raise EventManager vt=EvNPC id=" + std::to_string(event.eventId()) +
                           " value=" + std::to_string(npc->value()) + " npc=" + (*names)(npc->subject()));
        }
    } receiver;
    std::vector<std::string> log;
    camera.log = receiver.log = &log;
    camera.names = receiver.names = &local;
    receiver.common = &common;
    receiver.locks = &locks;
    events.attach(16, &receiver);
    events.refresh();

    std::vector<std::string> native;
    for (const std::shared_ptr<RetailLevelObject> old : {std::shared_ptr<RetailLevelObject>(),
                                                          std::shared_ptr<RetailLevelObject>(npc), vehicle})
        for (const std::int32_t mode : {0, 1})
            for (const auto &[caller, flags] : {std::pair<std::string, std::uint32_t>{"Stop", 0},
                                                {"arrest", 0}, {"arrest", 2}}) {
                common.setRaw(old);
                locks.setTarget(old);
                camera.value = mode;
                npc->setTargetingCharacter(&sentinel);
                RetailPlayerTargetBytes bytes{1, 1, 1};
                std::uint32_t flags240 = flags;
                char tag[96];
                std::snprintf(tag, sizeof tag, "%s old=%s mode=%d flags240=0x%x +417=0", caller.c_str(),
                              local(old.get()).c_str(), mode, flags);
                setRetailPlayerTarget(common, nullptr, caller == "arrest", flags240, bytes, playerTargets);
                log.push_back("Lock::setTarget " + local(locks.getInstance().target()));
                for (const auto &line : log)
                    native.push_back(std::string(tag) + ": " + line);
                log.clear();
                native.push_back(std::string(tag) + " = +0x108 " + local(common.entity().get()) +
                                 " +353 " + std::to_string(int(bytes.byte353.value_or(0xff))) +
                                 " +354 " + std::to_string(int(bytes.byte354.value_or(0xff))) +
                                 " +355 " + std::to_string(int(bytes.byte355.value_or(0xff))) +
                                 " npc+312 " + local(npc->targetingCharacterValue()));
            }
    events.detach(16, &receiver);
    events.refresh();
    world.tables.category[npc->cachedMetatype()] = savedCategory;

    // The oracle runs Stop, arrest, arrest with flags240 2 per mode and old target, in this order.
    std::vector<std::string> expected(std::begin(og564OriginalTrace), std::end(og564OriginalTrace));
    if (native != expected) {
        for (std::size_t i = 0; i < std::max(native.size(), expected.size()); ++i)
            std::cerr << (i < native.size() ? native[i] : "-") << "\n  vs " << (i < expected.size() ? expected[i] : "-")
                      << '\n';
        throw std::runtime_error("OG-564: _SetTarget(NULL, ...) of an old target differs from the original execution");
    }
    std::cout << "OG-564 _SetTarget(NULL, changeCamera) of an old target (Stop / Respawn / _arrest): " << expected.size()
              << " original rows equal" << std::endl;
}

void assets(const std::filesystem::path &directory) {
    ResourceFileSystem files(directory);
    RetailColladaAnimatorDatabase animators(files);
    World world;
    world.bind({files, animators, world.graph, world.clock, world.tables});
    auto &locks = *world.locks;
    Names names;

    auto targetScene = [&](const std::string &name) {
        auto scene = std::make_shared<RetailActorScene>(RetailActorLoadedResource::load(files, "./badge_glow.bdae"));
        names.map[&scene->root()] = name;
        return scene;
    };
    auto object = [&](const std::string &name, std::uint8_t metatype, std::int32_t category,
                      std::shared_ptr<RetailActorScene> scene) {
        world.tables.category[metatype] = category;
        auto o = std::make_shared<TestObject>(*world.level, metatype, std::move(scene));
        names.map[o.get()] = name;
        return o;
    };
    auto vehicle = object("vehicle", 10, 3, targetScene("vehicleScene"));
    auto npc = object("npc", 11, 5, targetScene("npcScene"));
    auto item = object("item", 12, 9, targetScene("itemScene"));
    auto sceneless = object("sceneless", 13, 5, nullptr);

    std::vector<std::string> native;
    auto record = [&](const std::string &tag) { native.push_back(state(tag, locks, names)); };

    world.clock.value = 0x12345678;
    auto &first = locks.getInstance();
    names.map[&first.billboardScene()] = "billboard0";
    record("getInstance#1");
    constructed("getInstance#1", first, world, names);
    native.push_back(std::string("getInstance#2 same=") + (&locks.getInstance() == &first ? "1" : "0"));

    const std::vector<std::pair<std::string, RetailLevelObject *>> steps{
        {"setTarget(0)", nullptr},          {"setTarget(vehicle)", vehicle.get()}, {"setTarget(vehicle)", vehicle.get()},
        {"setTarget(npc)", npc.get()},       {"setTarget(item)", item.get()},       {"setTarget(npc)", npc.get()},
        {"setTarget(sceneless)", sceneless.get()}, {"setTarget(0)", nullptr},       {"setTarget(0)", nullptr},
        {"setTarget(vehicle)", vehicle.get()}};
    for (std::size_t i = 0; i < steps.size(); ++i) {
        locks.getInstance().setTarget(steps[i].second);
        record(std::to_string(i) + " " + steps[i].first);
    }
    // OG-234: with a target the billboard is visible, and it draws as type 14 (TRANSPARENT_ALPHA_CHANNEL)
    // through the real setter: setChildrenMaterialType stored SMaterial +4 without notifyMaterialChanged,
    // and the mesh child's +0x155 (set since construction) makes its first registration cache the
    // transparent pass (onMaterialChanged 0x2a2dd9) from that stored type.
    {
        RetailMaterialRendererRegistry registry;
        retailCreateMaterialRenderers(registry);
        auto &scene = first.billboardScene();
        std::vector<RetailActorSceneNode *> meshes;
        for (std::vector<RetailActorSceneNode *> all{&scene.root()}; !all.empty();) {
            auto *node = all.back();
            all.pop_back();
            if (node->type() == retailSceneMeshType || node->type() == retailSceneSkinnedMeshType)
                meshes.push_back(node);
            for (auto *child : node->children())
                all.push_back(child);
        }
        require(!meshes.empty(), "sfx_lock.bdae has a mesh node");
        for (const auto *mesh : meshes)
            require(mesh->materialPasses().changed, "the billboard mesh's +0x155 is still set before its registration");
        const auto list = retailActorSceneDrawList(scene, nullptr, registry, std::nullopt);
        require(!list.surfaces.empty() && list.surfaces.size() == list.registrations.size(),
                "the targeted lock billboard registers its mesh buffers");
        for (std::size_t k = 0; k < list.surfaces.size(); ++k)
            require(list.surfaces[k].materialMode == CityMaterialMode::alphaChannel && list.registrations[k].transparentList,
                    "the lock billboard draws as type 14 in the transparent list");
        for (const auto *mesh : meshes) {
            const auto &passes = mesh->materialPasses();
            require(!passes.changed && passes.transparentCount == mesh->materialCount() && !passes.solidCount,
                    "registration cached the type-14 pass and cleared +0x155");
        }
        // OG-754: CustomBillboardSceneNode::OnAnimate 0x2f800d puts it at its parent, 100 higher over a vehicle.
        bool refused = false;
        try { scene.root().onAnimate(16); } catch (const std::logic_error &) { refused = true; }
        require(refused, "a visible billboard does not animate without the camera");
        scene.setBillboardCamera([] { return RetailActorBillboardCamera{{0.f, 0.f, 0.f}, {0.f, 100.f, 0.f}}; });
        vehicle->sceneNode()->root().setPosition({10.f, 20.f, 30.f});
        scene.root().onAnimate(32);
        require(scene.root().position() == std::array<float, 3>{10.f, 20.f, 130.f}, "the lock billboard stands over its target");
        {
            auto gone = std::make_shared<RetailActorScene>(RetailActorLoadedResource::load(files, "./badge_glow.bdae"));
            scene.root().setBillboardParent(&gone->root(), gone);
        }
        require(rejects([&] { scene.root().onAnimate(48); }), "a billboard whose parent's scene is gone does not animate");
        std::cout << "lock billboard draw: " << list.surfaces.size() << " type-14 surface(s), transparent list"
                  << std::endl;
    }
    auto *firstScene = &first.billboardScene().root();
    locks.clean();
    record("clean");
    require(std::find(world.graph.root().children().begin(), world.graph.root().children().end(), firstScene) !=
                world.graph.root().children().end(),
            "Lock::clean leaves the billboard under the scene root");
    world.clock.value = 0xfffffff0;
    auto &second = locks.getInstance();
    names.map[&second.billboardScene()] = "billboard1";
    record("getInstance#3");
    constructed("getInstance#3", second, world, names);
    // RetailPlayerTargetLock / RetailLevelObjectLock entry points (getInstance()->setTarget / target ==).
    locks.setTarget(npc);
    record("after-clean setTarget(npc)");
    require(locks.targets(*npc) && !locks.targets(*vehicle) && world.targets->lock().targets(*npc),
            "Lock::getInstance()->target == object");

    std::vector<std::string> expected;
    for (const char *line : og187OriginalTrace) {
        const std::string text(line);
        if (!isCall(text) && text.rfind("notifyTargeted(", 0) != 0)
            expected.push_back(text);
    }
    if (native != expected) {
        for (std::size_t i = 0; i < std::max(native.size(), expected.size()); ++i)
            std::cerr << (i < native.size() ? native[i] : "-") << "\n  vs " << (i < expected.size() ? expected[i] : "-")
                      << '\n';
        throw std::runtime_error("native Lock differs from the original execution");
    }
    std::cout << "Lock: " << expected.size() << " original state lines equal\n";

    // RetailExplosionHost's Lock rows.
    RetailLockExplosionTargets explosion(locks);
    require(explosion.lockTarget() == npc.get(), "lockTarget is Lock +4");
    explosion.lockClearTarget();
    require(explosion.lockTarget() == nullptr && !second.billboard().visible() && second.parentNode() == nullptr,
            "lockClearTarget is setTarget(0)");

    // The PlayerTest ctor's _SetTarget(0, false) (world-load step 9) over the production host:
    // camera mode read, no NPC notification, Lock::getInstance constructs, setTarget(NULL).
    struct Camera final : RetailPlayerTargetCamera {
        int modeReads = 0;
        std::int32_t mode() override { return ++modeReads, 0; }
        void enterMode(std::int32_t, RetailTargetEntity &, float, bool) override {
            throw std::logic_error("_SetTarget(0, false) with mode 0 enters no camera mode");
        }
    } camera;
    struct Combat final : RetailPlayerCombatSource {
        RetailCharacterCombatContext playerCombat(RetailTargetEntity &) override {
            throw std::logic_error("_SetTarget(0) never goes to combat idle");
        }
    } combat;
    WeaponHost weaponHost;
    WeaponObjects weaponObjects;
    std::int32_t context = -1;
    RetailWeaponAmmo ammo(context);
    struct ManagerHost final : RetailWeaponManagerHost {
        void toggleWeaponSelector(bool) override { throw std::logic_error("unused"); }
        std::uint32_t playerFlags240() override { throw std::logic_error("unused"); }
        bool playerVehicle() override { throw std::logic_error("unused"); }
        std::int32_t playerContextArmor(std::int32_t) override { throw std::logic_error("unused"); }
        RetailWeaponNode playerSceneNode() override { throw std::logic_error("unused"); }
        RetailWeaponNode characterSceneNode(const void *) override { throw std::logic_error("unused"); }
    } managerHost;
    RetailWeaponManager weapons(ammo, weaponObjects, weaponHost, managerHost);
    RetailEventManager events;
    RetailWorldPlayerTargets playerTargets(events, weapons, camera, combat, locks);
    locks.clean();
    auto playerEntity = object("player", 254, 5, nullptr);
    RetailCharacterTarget common(*playerEntity);
    RetailPlayerTargetBytes bytes{0, 0, 0};
    std::uint32_t flags240 = 0;
    world.clock.value = 7;
    setRetailPlayerTarget(common, nullptr, false, flags240, bytes, playerTargets);
    require(camera.modeReads == 1 && locks.current() && locks.current()->time() == 7 &&
                locks.current()->knownNull() && !locks.current()->billboard().visible() &&
                bytes.byte353 == 0 && bytes.byte354 == 0,
            "PlayerTest ctor _SetTarget(0, false) constructs the Lock and clears its target");
    require(&playerTargets.lock() == &locks && &playerTargets.camera() == &camera, "host getters");
    require(rejects([&] { playerTargets.notifyNpcTargeted(*npc, true, *playerEntity); }),
            "notifyNpcTargeted requires a native NPC");
    require(rejects([&] { world.targets->removeChild(*vehicle->sceneNode(), locks.current()->billboardScene()); }) == false,
            "removeChild of a non-child is the original no-op false");
    std::cout << "step-9 _SetTarget(0, false) over RetailWorldPlayerTargets: Lock constructed" << std::endl;

    setTargetNullOldTarget(world, locks, names, events, vehicle, *item);
}

// ---- OG-347: Lock::render 0x2fd291 against the original execution (retail_lock_render_original.inc)
struct NoRandom final : RetailRandomPositionSource {
    std::int32_t lrand48() override { throw std::logic_error("Lock::render draws no random number"); }
};
struct NoReloadSound final : RetailWeaponReloadSound {
    void playReloadSound(RetailWeapon &) override { throw std::logic_error("unused"); }
};
// A Character whose vt+0x50 getHealth / vt+0x4c getMaxHealth (Character 0x2f1475 / 0x2f146d: the +220 /
// +216 fields) log each read; every other slot render never reaches throws.
class HealthCharacter final : public RetailCharacter {
  public:
    std::vector<std::string> *log = nullptr;
    HealthCharacter(RetailCharacterWorld &world, std::shared_ptr<RetailActorScene> scene) : RetailCharacter(world) {
        storeObjectType(20);
        storeSceneNode(std::move(scene));
    }
    std::int32_t getHealth() override {
        if (log)
            log->push_back("getHealth");
        return RetailCharacter::getHealth();
    }
    std::int32_t getMaxHealth() override {
        if (log)
            log->push_back("getMaxHealth");
        return RetailCharacter::getMaxHealth();
    }
#define UNUSED_CHARACTER(sig) sig override { throw std::logic_error("Lock::render never reaches this Character slot"); }
    UNUSED_CHARACTER(void applyDamage(std::int32_t, RetailLevelObject *, bool))
    UNUSED_CHARACTER(void walkToLocation(const RetailActorHeadingPoint &))
    UNUSED_CHARACTER(void runToLocation(const RetailActorHeadingPoint &))
    UNUSED_CHARACTER(RetailWeapon *getWeapon())
    UNUSED_CHARACTER(std::int32_t npcCategory428())
    UNUSED_CHARACTER(void setNpcHitByCar(bool))
    UNUSED_CHARACTER(void setPlayerHitByCar())
    UNUSED_CHARACTER(RetailPhysicsOwnerState *lastHitVehicleIdentity())
    UNUSED_CHARACTER(void clearLastHitVehicle())
#undef UNUSED_CHARACTER
};

// The material0 current colour (SMaterial +0x54) of the first ordinary / skinned mesh node of each branch,
// the nodes CustomBillboardSceneNode::setColor 0x2f7ce9 reaches.
void billboardColors(RetailActorSceneNode &node, std::vector<std::uint32_t> &out) {
    if (node.type() == retailSceneMeshType || node.type() == retailSceneSkinnedMeshType) {
        out.push_back(node.materialOwner(0)->state().diffuse);
        return;
    }
    for (auto *child : node.children())
        billboardColors(*child, out);
}

std::vector<std::string> split(const std::string &text, char separator) {
    std::vector<std::string> out;
    std::string item;
    std::istringstream in(text);
    while (std::getline(in, item, separator))
        if (!item.empty())
            out.push_back(item);
    return out;
}

void lockRender(const std::filesystem::path &directory) {
    ResourceFileSystem files(directory);
    RetailColladaAnimatorDatabase animators(files);
    World world;
    world.bind({files, animators, world.graph, world.clock, world.tables});
    auto &locks = *world.locks;
    RetailCharacterGlobals globals;
    NoRandom random;
    std::int32_t context = -1;
    RetailWeaponAmmo ammo(context);
    NoReloadSound reloadSound;
    RetailCharacterWorld characterWorld{*world.level, globals, world.characters, random, ammo, reloadSound};
    auto character = std::make_shared<HealthCharacter>(
        characterWorld, std::make_shared<RetailActorScene>(RetailActorLoadedResource::load(files, "./badge_glow.bdae")));
    require(retailLevelObjectHealth(*character) == 100 && retailLevelObjectMaxHealth(*character) == 100,
            "Character vt+0x50 / vt+0x4c: the +220 / +216 fields (100 / 100 from the ctor)");
    auto plain = std::make_shared<TestObject>(*world.level, 21, nullptr);
    require(retailLevelObjectHealth(*plain) == 0 && retailLevelObjectMaxHealth(*plain) == 0,
            "LevelObject::getHealth 0x2f74f1 / getMaxHealth 0x2f74ed return 0");

    constexpr std::uint32_t sentinel = 0x01020304u;
    std::size_t rows = 0;
    for (const auto &row : originalLockRender) {
        // The original trace: calls in order, then " time=0x........".
        const std::string trace(row.trace);
        const auto cut = trace.rfind(" time=");
        const auto calls = split(trace.substr(0, cut), ',');
        const auto originalTime = static_cast<std::uint32_t>(std::stoul(trace.substr(cut + 8), nullptr, 16));
        std::vector<std::string> reads; // the target / timer reads (GetInstance and getTimer have no native statement)
        bool cleared = false, rendered = false;
        std::optional<std::uint32_t> color;
        std::optional<bool> visible;
        for (const auto &call : calls) {
            if (call == "getHealth" || call == "getMaxHealth" || call == "getRealTime")
                reads.push_back(call);
            else if (call == "setTarget(0)")
                cleared = true;
            else if (call.rfind("setColor(", 0) == 0)
                color = static_cast<std::uint32_t>(std::stoul(call.substr(9), nullptr, 16));
            else if (call == "setVisible(0)" || call == "setVisible(1)")
                visible = call == "setVisible(1)";
            else if (call == "render")
                rendered = true;
            else
                require(call == "GetInstance" || call == "getTimer", "unknown original call " + call);
        }
        require(rendered == (row.target), "the original renders the billboard exactly when +4 is set");

        // A fresh Lock whose +0 is the row's, targeting the Character (its scene: the billboard is shown).
        locks.clean();
        world.clock.value = row.time;
        auto &lock = locks.getInstance();
        require(lock.time() == row.time, "Lock +0 = getRealTime at construction");
        if (row.target) {
            character->setHealth(row.health);
            character->setMaxHealth(row.maxHealth);
            lock.setTarget(character.get());
            require(lock.billboard().visible() && lock.billboardScene().root().visible(), "setTarget shows the billboard");
        }
        auto &root = lock.billboardScene().root();
        setRetailActorColor(root, sentinel, 0);
        const bool visibleBefore = root.visible();
        std::vector<std::string> native;
        character->log = &native;
        world.clock.log = &native;
        world.clock.scripted = row.realTimes;
        locks.render(); // GS3DStuff::draw: Lock::getInstance()->render()
        character->log = nullptr;
        world.clock.log = nullptr;
        require(world.clock.scripted.empty(), "render consumed every original getRealTime value");

        std::vector<std::uint32_t> colors;
        billboardColors(root, colors);
        require(!colors.empty(), "sfx_lock.bdae has a mesh node");
        const auto tag = "Lock::render row " + std::to_string(rows) + " (" + trace + ")";
        require(native == reads, tag + ": the getHealth / getMaxHealth / getRealTime reads differ");
        require(lock.knownNull() == (!row.target || cleared), tag + ": the setTarget(0) of a dead target");
        for (const auto value : colors)
            require(value == (color ? *color : sentinel), tag + ": the setColor SColor differs");
        const bool expectedVisible = visible ? *visible : visibleBefore;
        require(root.visible() == expectedVisible && lock.billboard().visible() == expectedVisible,
                tag + ": the billboard setVisible differs");
        require(lock.time() == originalTime, tag + ": Lock +0 after render differs");
        ++rows;
    }
    // An expired nonnull target throws (the original reads a dangling LevelObject*).
    {
        locks.clean();
        auto &lock = locks.getInstance();
        auto doomed = std::make_shared<TestObject>(*world.level, 22, nullptr);
        lock.setTarget(doomed.get());
        doomed.reset();
        require(rejects([&] { locks.render(); }), "Lock::render over an expired target throws");
        lock.setTarget(nullptr);
    }
    locks.clean();
    std::cout << "Lock::render: " << rows << " original rows equal" << std::endl;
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
                throw std::invalid_argument("usage: retail_lock_test [--assets <dir>]");
        }
        notifyTargeted();
        if (!directory.empty()) {
            assets(directory);
            lockRender(directory);
        }
        std::cout << "retail_lock_test passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "retail_lock_test failed: " << error.what() << '\n';
        return 1;
    }
}
