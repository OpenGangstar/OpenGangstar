// OG-210 (cluster K14): the production WeaponManager / Weapon object hosts (world_host_weapon.h).
//
// Always: Character::switchWeapon 0x2f28ed / goFromCombatToIdle 0x2f27c9 (retailCharacterSwitchWeapon /
// retailCharacterGoFromCombatToIdle) and WeaponManager::createWeapon 0x33172d against ORIGINAL execution
// (tests/world_host_weapon_original.inc, port/build/og210/og210_oracle.py; OG-247 regenerated it with
// port/build/reviews/OG-247/og247_weapon_oracle.py, which adds the RPG's Load rows): every row's callee trace,
// refusal and final flags240. The createWeapon rows also show that the original links the Weapon into
// no GameObjectManager list (OG-243): its only callees are CreateGameObjectFromMetatype, setVisible(false)
// and AddGameObjectOfType (any other call fails the original run); LevelObject::Load preselects its +0x20
// list, so RemoveAndDestroy of it works (checked over the real manager with `--assets`).
//
// With `--assets <dir>`: the production RetailWorldWeaponHost over the retail scenes, behind a recorder
// that writes the og153_oracle token of each call:
//   * WeaponManager::createWeapon of every retail weapon type through the real GameObjectManager: the
//     Weapon::Load host calls (the constructFlash path) equal the original Weapon::Load trace of the same
//     record and scene facts, up to the production host's next blocker (OG-244 implements the nested
//     scene edges, OG-246 the CGameFactory root animator, OG-247 CColladaDatabase::constructNode 0x2971c9:
//     every gun's Load completes, the RPG's over its one-SNode scene without a root animator);
//   * WeaponManager::swapWeapon over the retail Player scene (./char_pthug.bdae): the original swap trace,
//     up to the same blocker;
//   * the scene-identity, construction-reference, timeline and refusal contracts of each method.
#include "world_host_weapon.h"

#include "filesystem.h"
#include "retail_actor_graph.h"
#include "retail_actor_resource.h"
#include "retail_actor_scene.h"
#include "retail_collada_animator.h"
#include "retail_game_object_manager.h"
#include "retail_scene_pool.h"
#include "retail_timeline.h"
#include "world_session.h"

#include <cstring>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
#include "world_host_weapon_original.inc"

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
std::uint32_t bits(float v) {
    std::uint32_t r;
    std::memcpy(&r, &v, 4);
    return r;
}
std::uint32_t fnv32(const std::string &text) {
    std::uint32_t h = 0x811c9dc5u;
    for (unsigned char c : text) {
        h ^= c;
        h *= 0x01000193u;
    }
    return h;
}
std::string hex(std::uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "%x", v);
    return b;
}
std::string words(const std::vector<std::uint32_t> &v) {
    std::string out;
    for (auto w : v)
        out += hex(w) + ' ';
    return out;
}

// ------------------------------------------------------------------ Character::switchWeapon rows
enum : std::uint32_t { SETANIM_ = 1, SPECIFIC_, WEAPON_, READY_, IDLE_, CREATEGO_, SETVIS_, ADDTYPE_ };

struct RecordingSwitch final : RetailCharacterWeaponSwitch {
    std::int32_t animation = 0;
    std::uint32_t flags = 0;
    std::unique_ptr<RetailWeapon> held;
    std::vector<std::uint32_t> trace;
    std::int32_t currentAnimation() override { return animation; }
    std::uint32_t &flags240() override { return flags; }
    void setAnimation(std::int32_t id, float speed, bool loop, bool rootMotion, bool directional) override {
        trace.insert(trace.end(), {SETANIM_, static_cast<std::uint32_t>(id), bits(speed), loop, rootMotion, directional});
    }
    std::int32_t specificAnimation(std::int32_t request) override {
        trace.insert(trace.end(), {SPECIFIC_, static_cast<std::uint32_t>(request)});
        return request + 0x100;
    }
    RetailWeapon *weapon() override {
        trace.push_back(WEAPON_);
        return held.get();
    }
    void ready(float speed) override { trace.insert(trace.end(), {READY_, bits(speed)}); }
    void goToIdle() override { trace.push_back(IDLE_); }
};

std::size_t characterRows() {
    std::size_t at = 0, refused = 0;
    for (std::size_t row = 0; row < originalCharacterRowsCount; ++row) {
        const auto *r = originalCharacterRows + at;
        const auto length = r[6];
        const std::vector<std::uint32_t> expected(r + 7, r + 7 + length);
        at += 7 + length;
        RecordingSwitch c;
        c.animation = static_cast<std::int32_t>(r[1]);
        c.flags = r[2];
        if (static_cast<std::int32_t>(r[3]) >= 0) {
            CityWeaponMetatype values{};
            values.name = "weapon";
            values.weaponType = static_cast<std::int32_t>(r[3]);
            c.held = std::make_unique<RetailWeapon>(values);
        }
        const auto error = rejection([&] {
            if (r[0] == 0)
                retailCharacterSwitchWeapon(c);
            else
                retailCharacterGoFromCombatToIdle(c);
        });
        const auto label = std::string(r[0] == 0 ? "switchWeapon" : "goFromCombatToIdle") + " animation " + hex(r[1]) +
                           " flags " + hex(r[2]) + " weapon " + hex(r[3]);
        require((error.empty() ? 0u : 1u) == r[4], label + ": refusal differs from the original (" + error + ")");
        require(c.flags == r[5], label + ": flags240 " + hex(c.flags) + " differs from the original " + hex(r[5]));
        require(c.trace == expected, label + ": trace " + words(c.trace) + "differs from the original " + words(expected));
        refused += r[4];
    }
    std::cout << originalCharacterRowsCount << " Character::switchWeapon / goFromCombatToIdle rows matched the original ("
              << refused << " original NULL dereferences refused)\n";
    return originalCharacterRowsCount;
}

// ------------------------------------------------------------------ WeaponManager::createWeapon rows
struct NullSelf final : RetailWeaponSelf {
    RetailWeaponNode node = nullptr;
    RetailLevelObject *object = nullptr;
    RetailWeaponNode sceneNode() override { return node; }
    std::uint32_t flags4() override { return 0; }
    RetailLevelObject *levelObject() override { return object; }
};
// The scene and the objects WeaponManager::createWeapon reaches, recorded as the oracle's endpoints.
struct CreateHost final : RetailWeaponHost, RetailWeaponObjects {
    std::vector<std::uint32_t> trace;
    std::int32_t made = 0;
    std::vector<std::unique_ptr<NullSelf>> selves;
    std::vector<std::unique_ptr<RetailWeaponState>> states;
    int nodeToken = 0;
    [[noreturn]] static void no(const char *m) { throw std::logic_error(std::string("unexpected ") + m); }
    // RetailWeaponObjects
    RetailWeaponState *createWeapon(std::int32_t metatype) override {
        trace.insert(trace.end(), {CREATEGO_, static_cast<std::uint32_t>(metatype)});
        if (made == 0)
            return nullptr;
        selves.push_back(std::make_unique<NullSelf>());
        if (made == 2)
            selves.back()->node = &nodeToken;
        selves.back()->object = reinterpret_cast<RetailLevelObject *>(selves.back().get()); // identity only
        states.push_back(std::make_unique<RetailWeaponState>(*selves.back(), *this, *this));
        return states.back().get();
    }
    RetailLevelObject *createRocket() override { no("createRocket"); }
    void addGameObjectOfType(RetailLevelObject *object) override {
        // RetailWeaponGameObjects: LevelObject::s_type[object +36]; a NULL object is the original NULL read.
        if (!object)
            throw RetailWeaponError("AddGameObjectOfType of a NULL object (original NULL dereference).");
        trace.insert(trace.end(), {ADDTYPE_, 4u});
    }
    void destroyWeapon(RetailWeaponState &) override { no("destroyWeapon"); }
    // RetailWeaponHost
    void setVisible(RetailWeaponNode node, bool v) override {
        require(node == &nodeToken, "createWeapon hides the weapon's scene node");
        trace.insert(trace.end(), {SETVIS_, v ? 1u : 0u});
    }
    std::uint32_t realTime() override { no("realTime"); }
    void playSound(std::int32_t) override { no("playSound"); }
    void recordWeapon(std::int32_t, bool) override { no("recordWeapon"); }
    void toggleWeaponSelector(bool) override { no("toggleWeaponSelector"); }
    void launchRocket(RetailLevelObject *, const RetailWeaponPoint &) override { no("launchRocket"); }
    void playBulletTrace(const RetailWeaponPoint &, const RetailWeaponPoint &, bool, const RetailWeaponPoint &) override {
        no("playBulletTrace");
    }
    RetailWeaponPoint muzzleOrigin(RetailWeaponNode) override { no("muzzleOrigin"); }
    void setPhotoTaken() override { no("setPhotoTaken"); }
    void addChild(RetailWeaponNode, RetailWeaponNode) override { no("addChild"); }
    void removeAll(RetailWeaponNode) override { no("removeAll"); }
    void remove(RetailWeaponNode) override { no("remove"); }
    void updateAbsolutePosition(RetailWeaponNode, bool) override { no("updateAbsolutePosition"); }
    void drop(RetailWeaponNode) override { no("drop"); }
    RetailWeaponNode sceneNodeFromUid(RetailWeaponNode, std::string_view) override { no("sceneNodeFromUid"); }
    std::optional<RetailWeaponTimeline> firstTimeline(RetailWeaponNode) override { no("firstTimeline"); }
    void setLoop(RetailWeaponTimeline, bool) override { no("setLoop"); }
    void jumpToStart(RetailWeaponTimeline) override { no("jumpToStart"); }
    void jumpToEnd(RetailWeaponTimeline) override { no("jumpToEnd"); }
    void setFlashCallback(RetailWeaponTimeline, RetailWeaponNode) override { no("setFlashCallback"); }
    RetailWeaponNode constructFlash(const std::string &) override { no("constructFlash"); }
    RetailWeaponNode constructSecondary(const std::string &) override { no("constructSecondary"); }
    void setMaterialFlag(RetailWeaponNode, std::uint32_t, bool) override { no("setMaterialFlag"); }
    void addToRoot(RetailWeaponNode) override { no("addToRoot"); }
};
struct NoPlayer final : RetailWeaponManagerHost {
    [[noreturn]] static void no(const char *m) { throw std::logic_error(std::string("unexpected ") + m); }
    void toggleWeaponSelector(bool) override { no("toggleWeaponSelector"); }
    std::uint32_t playerFlags240() override { no("playerFlags240"); }
    bool playerVehicle() override { no("playerVehicle"); }
    std::int32_t playerContextArmor(std::int32_t) override { no("playerContextArmor"); }
    RetailWeaponNode playerSceneNode() override { no("playerSceneNode"); }
    RetailWeaponNode characterSceneNode(const void *) override { no("characterSceneNode"); }
};

std::size_t createRows() {
    std::size_t at = 0;
    for (std::size_t row = 0; row < originalCreateRowsCount; ++row) {
        const auto *r = originalCreateRows + at;
        const auto length = r[4];
        const std::vector<std::uint32_t> expected(r + 5, r + 5 + length);
        at += 5 + length;
        std::int32_t context = 0;
        RetailWeaponAmmo ammo(context);
        CreateHost host;
        host.made = static_cast<std::int32_t>(r[1]);
        NoPlayer player;
        RetailWeaponManager manager(ammo, host, host, player);
        RetailWeaponState *made = nullptr;
        const auto error = rejection([&] { made = manager.createWeapon(static_cast<std::int32_t>(r[0])); });
        const auto label = "createWeapon(" + std::to_string(static_cast<std::int32_t>(r[0])) + "), made " + hex(r[1]);
        require((error.empty() ? 0u : 1u) == r[2], label + ": refusal differs from the original (" + error + ")");
        require((made ? 1u : 0u) == r[3], label + ": the result differs from the original");
        require(host.trace == expected, label + ": trace " + words(host.trace) + "differs from the original " + words(expected));
    }
    std::cout << originalCreateRowsCount << " WeaponManager::createWeapon rows matched the original (no GameObjectManager "
                                            "list Add: OG-243)\n";
    return originalCreateRowsCount;
}

// ------------------------------------------------------------------ retail assets
// og153_oracle.OP codes.
enum Op : std::uint32_t {
    SETVIS = 1, TLLOOP, TLJUMP, PLAY, RECORD, TOGGLE, TIME = 11, PHOTO = 12, CFLASH = 13, CSEC = 14, MATFLAG = 15,
    ADDCHILD = 17, DROP, UPDABS, ROOTADD, REMOVEALL, REMOVE, UID, ANIM = 30, ORIGIN = 29, LAUNCH = 9, TRACE = 10,
};
using Token = std::vector<std::uint32_t>;
std::string tokens(const std::vector<Token> &list) {
    std::string out;
    for (const auto &t : list)
        out += "[" + words(t) + "] ";
    return out;
}
std::vector<std::vector<Token>> rowsOf(const std::uint32_t *data, std::size_t count, std::size_t head,
                                       std::vector<std::vector<std::uint32_t>> &heads) {
    std::vector<std::vector<Token>> out;
    std::size_t at = 0;
    for (std::size_t row = 0; row < count; ++row) {
        heads.emplace_back(data + at, data + at + head);
        const auto n = data[at + head];
        at += head + 1;
        std::vector<Token> list;
        for (std::uint32_t i = 0; i < n; ++i) {
            const auto length = data[at];
            list.emplace_back(data + at + 1, data + at + 1 + length);
            at += 1 + length;
        }
        out.push_back(std::move(list));
    }
    return out;
}

// The production host behind a recorder: each K14 call is logged as its og153 token (identities numbered
// by first mention) and forwarded; the first refusal freezes the log. The K11 / K12 / K13 rows are other
// clusters' and are recorded only.
struct Recorder final : RetailWeaponHost {
    RetailWorldWeaponHost &host;
    std::vector<Token> trace;
    std::map<const void *, std::uint32_t> ids;
    std::string refusal;
    explicit Recorder(RetailWorldWeaponHost &h) : host(h) {}
    void reset() {
        trace.clear();
        ids.clear();
        refusal.clear();
    }
    std::uint32_t id(const void *p) {
        if (!p)
            return 0;
        const auto found = ids.find(p);
        if (found != ids.end())
            return found->second;
        const auto next = static_cast<std::uint32_t>(ids.size() + 1);
        ids[p] = next;
        return next;
    }
    void log(Token t) {
        if (refusal.empty())
            trace.push_back(std::move(t));
    }
    template <class F> auto run(F f) -> decltype(f()) {
        try {
            return f();
        } catch (const std::exception &e) {
            if (refusal.empty())
                refusal = e.what();
            throw;
        }
    }
    static std::uint32_t uidCode(std::string_view uid) {
        return uid == "l_h_weapon-node" ? 0u : uid == "r_h_weapon-node" ? 1u : uid == "flash_dummy_gun-node" ? 2u : 99u;
    }
    std::uint32_t realTime() override {
        log({TIME});
        return run([&] { return host.realTime(); });
    }
    void playSound(std::int32_t id) override { log({PLAY, static_cast<std::uint32_t>(id)}); }
    void recordWeapon(std::int32_t type, bool locked) override { log({RECORD, static_cast<std::uint32_t>(type), locked}); }
    void toggleWeaponSelector(bool show) override { log({TOGGLE, show}); }
    void launchRocket(RetailLevelObject *r, const RetailWeaponPoint &d) override {
        log({LAUNCH, id(r)});
        run([&] { host.launchRocket(r, d); });
    }
    void playBulletTrace(const RetailWeaponPoint &s, const RetailWeaponPoint &t, bool f, const RetailWeaponPoint &i) override {
        log({TRACE});
        run([&] { host.playBulletTrace(s, t, f, i); });
    }
    RetailWeaponPoint muzzleOrigin(RetailWeaponNode n) override {
        log({ORIGIN, id(n)});
        return run([&] { return host.muzzleOrigin(n); });
    }
    void setPhotoTaken() override {
        log({PHOTO});
        run([&] { host.setPhotoTaken(); });
    }
    void setVisible(RetailWeaponNode n, bool v) override {
        log({SETVIS, id(n), v});
        run([&] { host.setVisible(n, v); });
    }
    void addChild(RetailWeaponNode p, RetailWeaponNode c) override {
        const auto a = id(p);
        log({ADDCHILD, a, id(c)});
        run([&] { host.addChild(p, c); });
    }
    void removeAll(RetailWeaponNode n) override {
        log({REMOVEALL, id(n)});
        run([&] { host.removeAll(n); });
    }
    void remove(RetailWeaponNode n) override {
        log({REMOVE, id(n)});
        run([&] { host.remove(n); });
    }
    void updateAbsolutePosition(RetailWeaponNode n, bool v) override {
        log({UPDABS, id(n), v});
        run([&] { host.updateAbsolutePosition(n, v); });
    }
    void drop(RetailWeaponNode n) override {
        log({DROP, id(n)});
        run([&] { host.drop(n); });
    }
    RetailWeaponNode sceneNodeFromUid(RetailWeaponNode n, std::string_view uid) override {
        log({UID, id(n), uidCode(uid)});
        return run([&] { return host.sceneNodeFromUid(n, uid); });
    }
    std::optional<RetailWeaponTimeline> firstTimeline(RetailWeaponNode n) override {
        log({ANIM, id(n)});
        return run([&] { return host.firstTimeline(n); });
    }
    void setLoop(RetailWeaponTimeline t, bool v) override {
        log({TLLOOP, id(t), v});
        run([&] { host.setLoop(t, v); });
    }
    void jumpToStart(RetailWeaponTimeline t) override {
        log({TLJUMP, id(t), 0});
        run([&] { host.jumpToStart(t); });
    }
    void jumpToEnd(RetailWeaponTimeline t) override {
        log({TLJUMP, id(t), 1});
        run([&] { host.jumpToEnd(t); });
    }
    void setFlashCallback(RetailWeaponTimeline t, RetailWeaponNode n) override {
        run([&] { host.setFlashCallback(t, n); }); // the oracle reads the controller's +8 / +0xc (no token)
    }
    RetailWeaponNode constructFlash(const std::string &name) override {
        log({CFLASH, fnv32(name)});
        return run([&] { return host.constructFlash(name); });
    }
    RetailWeaponNode constructSecondary(const std::string &name) override {
        log({CSEC, fnv32(name)});
        return run([&] { return host.constructSecondary(name); });
    }
    void setMaterialFlag(RetailWeaponNode n, std::uint32_t f, bool v) override {
        log({MATFLAG, id(n), f, v});
        run([&] { host.setMaterialFlag(n, f, v); });
    }
    void addToRoot(RetailWeaponNode n) override {
        log({ROOTADD, id(n)});
        run([&] { host.addToRoot(n); });
    }
};
// A refusal at an original token is the production host's precise blocker for that call.
bool blockerAt(const Token &t, const std::string &refusal) {
    // OG-244: scene edges are implemented; only moving / dropping an authored node is refused.
    const bool nested = refusal.find("authored") != std::string::npos;
    return (t[0] == ADDCHILD || t[0] == REMOVEALL || t[0] == REMOVE) ? nested
           : t[0] == ANIM ? refusal.find("getAnimators") != std::string::npos
                          : false;
}

struct StrictSound final : RetailWorldWeaponSound {
    void playWeaponSound(std::int32_t) override { throw std::logic_error("K12 SoundManager::playEx (test: none)"); }
};
struct StrictCombat final : RetailPlayerCombatSource {
    RetailCharacterCombatContext playerCombat(RetailTargetEntity &) override {
        throw std::logic_error("K05 Player combat view (test: none)");
    }
};
struct LevelHosts final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    RetailCharacterTarget &player() override { throw std::logic_error("No Player during weapon creation."); }
    RetailLevelObjectLock &lock() override { throw std::logic_error("No Lock during weapon creation."); }
    void removeChild(RetailActorScene &, RetailActorScene &) override { throw std::logic_error("No highlight."); }
};
struct Creators final : RetailGameObjectFactory {
    RetailLevelObjectFactory &factory;
    RetailWeaponHost &host;
    RetailWeaponObjects *objects = nullptr;
    std::optional<RetailWeaponRecord> captured;
    Creators(RetailLevelObjectFactory &f, RetailWeaponHost &h) : factory(f), host(h) {}
    [[noreturn]] static void other() { throw std::logic_error("Not a weapon metatype."); }
    std::shared_ptr<RetailLevelObject> createVehicle(RetailLevelObjectWorld &, RetailVehicleRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createWeapon(RetailLevelObjectWorld &w, RetailWeaponRecord r) override {
        captured = r;
        return retailCreateWeaponObject(w, std::move(r), factory, host, *objects);
    }
    std::shared_ptr<RetailLevelObject> createNpc(RetailLevelObjectWorld &, RetailNpcRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createCheckpoint(RetailLevelObjectWorld &, RetailCheckpointRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createShop(RetailLevelObjectWorld &, RetailCheckpointRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createSceneCamera(RetailLevelObjectWorld &, RetailSceneCameraRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createTransformation(RetailLevelObjectWorld &, RetailMarkerRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createRocket(RetailLevelObjectWorld &, RetailRocketRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createPath(RetailLevelObjectWorld &, RetailPathRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createItem(RetailLevelObjectWorld &, RetailItemRecord) override { other(); }
    void createSpawnPoint(RetailLevelObjectWorld &, RetailSpawnPointRecord) override { other(); }
};

// The world the production host borrows (no session: the K11 / K13 / step-9 / step-12 parts are absent).
struct World {
    ResourceFileSystem files;
    RetailActorGraph graph;
    RetailDeviceTimer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    RetailColladaAnimatorDatabase animators{files};
    RetailColladaSceneFactory gameFactory{files, animators, RetailColladaSceneFactory::Kind::gameFactory};
    StrictSound sound;
    StrictCombat combat;
    RetailWorldWeaponOwners owners{
        files, graph, animators, gameFactory, timer, tables, sound, combat,
        []() -> RetailWorldHud & { throw std::logic_error("K11 CHudManager (test: none)"); },
        []() -> RetailWorldAchievements & { throw std::logic_error("K13 AchievementManager (test: none)"); },
        []() -> RetailBulletTraceManager * { return nullptr; }, []() -> RetailPlayerObject * { return nullptr; },
        []() -> RetailPlayerTargetHost * { return nullptr; }};
    RetailWorldWeaponHost host{owners};
    Recorder recorder{host};
    explicit World(const std::filesystem::path &directory) : files(directory) { tables.setup(); }
};

// The scene facts the original trace depends on: flash_dummy_gun-node in the weapon scene, the flash
// scene's animator (0 none, 1 a timeline, 2 a NULL controller).
struct Facts {
    std::uint32_t dummy = 0, flashAnim = 0, mainAnim = 0;
};
Facts facts(World &w, const std::string &model, const std::string &node, const std::string &muzzle) {
    Facts f;
    // LevelObject::Load 0x317216: a record naming an SNode (the RPG) constructs that subtree
    // (constructNode 0x2971c9), whose root carries no animator (no constructScene(bool) tail).
    const auto scene = node.empty() ? w.gameFactory.constructScene(model) : w.gameFactory.constructNode(model, node);
    require(scene != nullptr, "the weapon record's scene / SNode exists");
    f.dummy = scene->root().findUid("flash_dummy_gun-node") ? 1u : 0u;
    if (node.empty()) {
        const auto main = w.animators.constructAnimator(model); // constructScene(name, factory)'s 0x297d8d animator
        f.mainAnim = !main ? 0u : main->timeline() ? 1u : 2u;
    } else {
        require(scene->root().animatorCount() == 0, "a constructNode root has no animator");
        f.mainAnim = 0;
    }
    if (!muzzle.empty()) {
        const auto animator = w.animators.constructAnimator(muzzle);
        f.flashAnim = !animator ? 0u : animator->timeline() ? 1u : 2u;
    }
    return f;
}

// The native trace is the original's up to a production blocker at the original's next token.
void comparePrefix(const std::vector<Token> &native, const std::vector<Token> &original, const std::string &refusal,
                   const std::string &label) {
    require(native.size() <= original.size(), label + ": more calls than the original: " + tokens(native) + "| original " +
                                                  tokens(original));
    for (std::size_t i = 0; i < native.size(); ++i)
        require(native[i] == original[i], label + ": call " + std::to_string(i) + " differs: " + tokens(native) +
                                              "| original " + tokens(original));
    if (refusal.empty()) {
        require(native.size() == original.size(), label + ": the native run ended early: " + tokens(native) +
                                                      "| original " + tokens(original));
        return;
    }
    require(!native.empty() && blockerAt(native.back(), refusal),
            label + ": refusal '" + refusal + "' is not the production blocker of the last call " + tokens(native));
}

std::size_t loadCases(World &w) {
    std::vector<std::vector<std::uint32_t>> heads;
    const auto rows = rowsOf(originalLoadRows, originalLoadRowsCount, 6, heads);
    const auto metatypes = loadCityMetatypeCatalog(w.files);
    LevelHosts levelHosts;
    Creators creators(w.gameFactory, w.recorder);
    RetailGameObjectManager manager({w.tables, metatypes, w.pools, w.graph, levelHosts, levelHosts, w.gameFactory, creators});
    RetailWeaponGameObjects objects(manager);
    creators.objects = &objects;
    std::int32_t context = 0;
    RetailWeaponAmmo ammo(context);
    NoPlayer player;
    RetailWeaponManager weapons(ammo, objects, w.recorder, player);
    std::size_t matched = 0, completed = 0;
    for (std::int32_t type = 0; type < 10; ++type) {
        w.recorder.reset();
        creators.captured.reset();
        const auto before = manager.lists().typeCount(4);
        RetailWeaponState *weapon = nullptr;
        const auto error = rejection([&] { weapon = weapons.createWeapon(type); });
        require(creators.captured.has_value() || !error.empty(), "createWeapon(" + std::to_string(type) + ") made no Weapon");
        const auto label = "createWeapon(" + std::to_string(type) + ")";
        if (type == 0) {
            // Fists: no scene and no muzzle flash, so Load makes no host call; createWeapon adds the type.
            require(error.empty() && weapon && w.recorder.trace.empty() && manager.lists().typeCount(4) == before + 1,
                    label + ": Fists load without host calls (" + error + ")");
            // OG-243: createWeapon links the Weapon into no list, but LevelObject::Load preselected its
            // +0x20 list (0x3171ca getObjectList, 0x3171d2 str): GameObjectManager::RemoveAndDestroy
            // 0x315f05 reaches that list's RemoveAndDestroy, whose Remove of a never-linked entity only
            // clears +0x20 (GameObjectList::Remove 0x314b29), then deletes it. No throw.
            auto *object = weapon->self().levelObject();
            require(object->objectList() != nullptr && !object->linked(),
                    label + ": the created Weapon is preselected, not linked (LevelObject::Load step 6)");
            const auto count = manager.lists().typeCount(4);
            manager.lists().removeAndDestroy(object);
            require(manager.lists().typeCount(4) == count - 1,
                    label + ": RemoveAndDestroy of a createWeapon Weapon (OG-243: ~NPC's call) destroys it");
            ++completed;
            continue;
        }
        require(creators.captured.has_value(), label + ": LevelObject::Load completes (" + error + ")");
        const auto &record = *creators.captured;
        require((type == 7) == !record.basic.node.empty(), label + ": only the RPG's record names an SNode");
        const auto f = facts(w, record.basic.model, record.basic.node, record.muzzleName);
        const std::vector<Token> *original = nullptr;
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (heads[i][0] == static_cast<std::uint32_t>(type) && heads[i][1] == f.dummy && heads[i][2] == f.flashAnim &&
                heads[i][3] == f.mainAnim) {
                require(heads[i][4] == fnv32(record.basic.model) && heads[i][5] == fnv32(record.muzzleName),
                        label + ": the retail record differs from the oracle's");
                original = &rows[i];
            }
        require(original != nullptr, label + ": no original trace for these scene facts");
        auto native = w.recorder.trace;
        const auto refusal = w.recorder.refusal.empty() ? error : w.recorder.refusal;
        if (error.empty()) {
            // After Weapon::Load: createWeapon's setVisible(main, false), then AddGameObjectOfType.
            require(!native.empty() && native.back()[0] == SETVIS && native.back()[2] == 0,
                    label + ": createWeapon hides the loaded weapon");
            native.pop_back();
            require(manager.lists().typeCount(4) == before + 1 && !weapon->self().levelObject()->linked(),
                    label + ": one more category-4 object, linked into no list (OG-243)");
            ++completed;
        }
        comparePrefix(native, *original, error.empty() ? std::string() : refusal, label);
        std::cout << "  " << label << " (dummy " << f.dummy << ", flash animator " << f.flashAnim << ", weapon animator " << f.mainAnim << "): " << native.size()
                  << " of " << original->size() << " original Weapon::Load calls"
                  << (error.empty() ? std::string(", completed") : ", stops: " + refusal) << '\n';
        ++matched;
    }
    std::cout << matched << " retail Weapon::Load traces matched the original through the production host (" << completed
              << " weapons completed)\n";
    return matched;
}

// The WeaponManager's Player reads over the retail Player scene (no PlayerTest in this test).
struct ScenePlayer final : RetailWeaponManagerHost {
    RetailWeaponNode scene = nullptr;
    void toggleWeaponSelector(bool) override {}
    std::uint32_t playerFlags240() override { return 0; }
    bool playerVehicle() override { return false; }
    std::int32_t playerContextArmor(std::int32_t) override { return 0; }
    RetailWeaponNode playerSceneNode() override { return scene; }
    RetailWeaponNode characterSceneNode(const void *) override { return scene; }
};
struct SceneWeapons final : RetailWeaponObjects {
    World &w;
    std::vector<std::unique_ptr<NullSelf>> selves;
    std::vector<std::unique_ptr<RetailWeaponState>> states;
    std::vector<std::shared_ptr<RetailActorScene>> scenes;
    explicit SceneWeapons(World &world) : w(world) {}
    RetailWeaponState *createWeapon(std::int32_t metatype) override {
        static constexpr std::int32_t order[] = {50, 8, 41, 0, 128, 155, 42, 123, 130, 11};
        std::int32_t type = 0;
        while (order[type] != metatype)
            ++type;
        selves.push_back(std::make_unique<NullSelf>());
        if (type != 0) { // a gun: its LevelObject scene, a global-root edge (LevelObject::Load)
            auto scene = w.gameFactory.constructScene("./gun_beretta.bdae");
            w.graph.attachActor(scene);
            selves.back()->node = scene.get();
            scenes.push_back(scene);
        }
        states.push_back(std::make_unique<RetailWeaponState>(*selves.back(), w.recorder, *this));
        CityWeaponMetatype values{};
        values.name = "weapon";
        values.weaponType = type;
        values.doubleWeapon = type == 2 || type == 6;
        values.twoHanded = type == 3 || type == 4 || type == 7 || type == 8;
        states.back()->loadScalars(values);
        return states.back().get();
    }
    RetailLevelObject *createRocket() override { throw std::logic_error("createRocket"); }
    void addGameObjectOfType(RetailLevelObject *) override {}
    void destroyWeapon(RetailWeaponState &) override {}
};

std::size_t swapCases(World &w) {
    std::vector<std::vector<std::uint32_t>> heads;
    const auto rows = rowsOf(originalSwapRows, originalSwapRowsCount, 1, heads);
    auto resource = RetailActorLoadedResource::load(w.files, "./char_pthug.bdae");
    auto playerScene = std::make_shared<RetailActorScene>(resource);
    w.graph.attachActor(playerScene);
    std::int32_t context = 0;
    RetailWeaponAmmo ammo(context);
    SceneWeapons objects(w);
    ScenePlayer player;
    player.scene = playerScene.get();
    RetailWeaponManager weapons(ammo, objects, w.recorder, player);
    weapons.init();
    const int character = 0;
    weapons.setPlayer(&character);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        w.recorder.reset();
        const auto id = static_cast<std::int32_t>(heads[i][0]);
        const auto error = rejection([&] { weapons.swapWeapon(id); });
        const auto label = "swapWeapon(" + std::to_string(id) + ")";
        comparePrefix(w.recorder.trace, rows[i], error.empty() ? std::string() : w.recorder.refusal, label);
        std::cout << "  " << label << ": " << w.recorder.trace.size() << " of " << rows[i].size() << " original calls"
                  << (error.empty() ? std::string(", completed") : ", stops: " + error) << '\n';
    }
    // The Player scene's hand nodes, as the production host resolved them.
    auto *right = static_cast<RetailActorSceneNode *>(w.host.sceneNodeFromUid(playerScene.get(), "r_h_weapon-node"));
    require(right && w.host.liveNode(right) == right && right->uid() == "r_h_weapon-node",
            "getSceneNodeFromUID(r_h_weapon-node) on the retail Player scene");
    std::cout << rows.size() << " WeaponManager::swapWeapon traces matched the original through the production host\n";
    return rows.size();
}

// Each method's contract on the native owners.
void contracts(World &w) {
    auto &h = w.host;
    const std::string flashName = "./beretta_flash.bdae";
    // constructFlash 0x297e45: a DefaultFactory scene with constructScene(bool)'s animator, held once.
    auto *flash = h.constructFlash(flashName);
    auto scene = h.constructedScene(flash);
    require(scene && scene.get() == flash && h.heldReferences(flash) == 1 && h.liveNode(flash) == &scene->root() &&
                scene->root().animatorCount() == 1,
            "constructFlash: the scene, its root animator, one construction reference");
    // firstTimeline: the root animator's timeline; the controller calls.
    const auto timelineId = h.firstTimeline(flash);
    require(timelineId && *timelineId && h.liveTimeline(*timelineId), "getAnimators()->first->getTimelineCtrl()");
    auto &timeline = *h.liveTimeline(*timelineId);
    h.setLoop(*timelineId, true);
    require(timeline.getLoop(), "setLoop(true)");
    h.setLoop(*timelineId, false);
    h.jumpToEnd(*timelineId);
    require(timeline.timeMs() == timeline.currentClipEnd(), "jumpTo(+0x14): the clip's end");
    h.jumpToStart(*timelineId);
    require(timeline.timeMs() == timeline.startTime(), "jumpTo(+0x10)");
    h.setFlashCallback(*timelineId, flash);
    // setVisible / setMaterialFlag / updateAbsolutePosition on the scene's ISceneNode.
    h.setVisible(flash, false);
    require(!scene->root().visible(), "setVisible(false)");
    h.setVisible(flash, true);
    h.setMaterialFlag(flash, 16, true);
    h.updateAbsolutePosition(flash, true);
    // addToRoot / remove: the global root's actor edge; muzzleOrigin of a root child is the root's.
    h.addToRoot(flash);
    require(scene->root().parent() == &w.graph.root(), "addToRoot: a global-root child");
    const auto origin = h.muzzleOrigin(flash);
    require(origin == RetailWeaponPoint{w.graph.root().absolute()[12], w.graph.root().absolute()[13],
                                        w.graph.root().absolute()[14]},
            "muzzleOrigin: getParent()->getAbsolutePosition()");
    h.remove(flash);
    require(!scene->root().parent(), "remove: Parent->removeChild(this)");
    h.remove(flash); // parentless: no effect
    // drop: the construction reference; the scene dies with the last owner.
    std::weak_ptr<RetailActorScene> weak = scene;
    scene.reset();
    h.drop(flash);
    require(weak.expired() && !h.liveNode(flash) && h.heldReferences(flash) == 0, "drop: the last reference frees the scene");
    require(rejection([&] { h.drop(flash); }).find("no live scene") != std::string::npos,
            "a dead identity is refused, never dereferenced");
    // getSceneNodeFromUID: the flash_dummy_gun-node of a CGameFactory weapon scene, and NULL for a missing UID.
    auto *gun = h.constructSecondary("./gun_beretta.bdae");
    // OG-246: the CGameFactory construction ran constructScene(bool) 0x297d8d's tail itself; the host adds
    // no second animator, and Weapon::Load's getAnimators()->first->getTimelineCtrl() is that animator's.
    {
        auto gunScene = h.constructedScene(gun);
        require(gunScene && gunScene->root().animatorCount() == 1,
                "constructSecondary: the CGameFactory scene's one constructScene(true) animator");
        const auto gunTimeline = h.firstTimeline(gun);
        require(gunTimeline && *gunTimeline &&
                    h.liveTimeline(*gunTimeline) == retailFirstAnimatorTimeline(gunScene->root()),
                "firstTimeline of the CGameFactory gun: its root animator's controller");
    }
    auto *dummy = h.sceneNodeFromUid(gun, "flash_dummy_gun-node");
    require(h.sceneNodeFromUid(gun, "no-such-node") == nullptr, "getSceneNodeFromUID of a missing UID is NULL");
    if (dummy) {
        require(h.liveNode(dummy) && h.liveNode(dummy)->uid() == "flash_dummy_gun-node", "the dummy node identity");
        // OG-244: Weapon::loadWeaponFlash's nested scene edge, the muzzle flash under the gun's dummy.
        auto *flash2 = h.constructFlash(flashName);
        auto *dummyNode = h.liveNode(dummy);
        auto *flashRoot = h.liveNode(flash2);
        h.addChild(dummy, flash2);
        require(flashRoot->parent() == dummyNode && dummyNode->children().back() == flashRoot &&
                    flashRoot->edgeGrabbed(),
                "addChild(flash_dummy_gun-node, flash): a nested edge holding its grab");
        h.addChild(dummy, nullptr); // 0x273480: NULL changes nothing
        h.addChild(dummy, dummy);   // 0x273484: itself changes nothing
        require(dummyNode->children().back() == flashRoot, "addChild(NULL) / addChild(this) change nothing");
        h.drop(flash2);
        require(h.liveNode(flash2) == flashRoot && h.heldReferences(flash2) == 0,
                "the nested edge keeps the dropped flash alive");
        require(h.muzzleOrigin(flash2) == RetailWeaponPoint{dummyNode->absolute()[12], dummyNode->absolute()[13],
                                                            dummyNode->absolute()[14]},
                "muzzleOrigin of the nested flash: the dummy's absolute position");
        h.setVisible(gun, false);
        require(!flashRoot->visible() && flashRoot->locallyVisible(), "an invisible gun hides its nested flash");
        h.setVisible(gun, true);
        require(flashRoot->visible(), "visibility returns through the nested edge");
        require(!rejection([&] { h.addChild(gun, dummy); }).empty(), "moving an authored node is refused");
        std::weak_ptr<RetailActorScene> nestedWeak = h.constructedScene(flash2);
        const auto authoredChildren = dummyNode->children().size() - 1;
        if (authoredChildren)
            require(rejection([&] { h.removeAll(dummy); }).find("authored") != std::string::npos &&
                        flashRoot->parent() == dummyNode,
                    "removeAll of a dummy with authored children is refused before any change");
        h.remove(flash2);
        require(nestedWeak.expired() && dummyNode->children().size() == authoredChildren && !h.liveNode(flash2),
                "remove: the nested edge's drop frees the flash");
        std::cout << "  addChild / remove under flash_dummy_gun-node: nested scene edge\n";
    }
    h.addToRoot(gun);
    h.drop(gun); // the root keeps it
    require(h.liveNode(gun) && h.heldReferences(gun) == 0, "the root edge keeps the dropped secondary gun");
    // Refusals.
    require(!rejection([&] { h.setVisible(nullptr, true); }).empty(), "setVisible(NULL)");
    int unknown = 0;
    require(rejection([&] { h.setVisible(&unknown, true); }).find("no live scene") != std::string::npos,
            "an identity no owner knows");
    // OG-277: Weapon::photo stores through the K11 RetailWorldHud (world_host_hud og277photo); none here.
    require(rejection([&] { h.setPhotoTaken(); }).find("K11 CHudManager (test: none)") != std::string::npos,
            "Weapon::photo resolves the K11 CHudManager");
    require(rejection([&] { h.playBulletTrace({}, {}, false, {}); }).find("0x2dacd9") != std::string::npos,
            "PlayBulletTrace before step 12");
    require(rejection([&] { h.launchRocket(nullptr, {}); }).find("NULL") != std::string::npos, "launch of NULL");
    require(h.realTime() <= w.timer.getRealTime(), "realTime: the device clock");
    RetailWorldWeaponManagerHost managerHost(w.owners);
    RetailWorldPlayerWeaponHost playerHost(w.owners);
    require(rejection([&] { managerHost.playerSceneNode(); }).find("step 9") != std::string::npos &&
                rejection([&] { playerHost.target(); }).find("step 9") != std::string::npos,
            "the Player reads before load step 9");
    std::cout << "K14 production host contracts passed\n";
}
} // namespace

int main(int argc, char **argv) {
    try {
        characterRows();
        createRows();
        if (argc >= 3 && std::string(argv[1]) == "--assets") {
            World w(argv[2]);
            loadCases(w);
            swapCases(w);
            contracts(w);
        }
        std::cout << "World host weapon checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
