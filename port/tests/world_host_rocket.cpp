// OG-212 (cluster K16): the production RetailRocketObjectHost (world_host_rocket.h).
//
// Always:
//   * Character::onRocketLaunched 0x2f1d79 (retailCharacterOnRocketLaunched) against ORIGINAL execution
//     (tests/world_host_rocket_oracle.inc, port/build/reviews/OG-212/og212_oracle.py): every row's
//     movementFlags word after the call;
//   * a Rocket over the native owners (RetailRocketObject, the K14 RetailWorldWeaponHost, a synthetic
//     height terrain, the K12 RetailWorldSound over RetailAudio): Rocket::Load without a Player stops at
//     the original NULL owner dereference after `new PhysicAttributes(1, NULL)`; the PhysicAttributes rows
//     (getIndex, SetPhysicInfo, GetHeight, SetIsOnGround) equal the existing PhysicAttributes(1, NULL) owner
//     (RetailFollowCameraPhysics, OG-173) fed the same inputs; the PhysicsBodyData owner registry; the
//     playSound bracket; and every explicit refusal (NULL scene, no Player, no terrain).
//
// With `--assets <dir>`: the retail Rocket metatype's scene (CreateGameObjectFromMetatype(126)'s record):
// the scene rows, PhysicsBodyData's FindAMesh node read, Rocket::Load's attach under the RPG's
// rocket_dummy_gun-node (./gun_rpg.bdae) through the K14 host's nested scene edge and the extra grab,
// Rocket::launch's reparent to the root keeping the absolute transform (setRelativeTransformation
// 0x274185), and ~LevelObject's remove() 0x2728fd of the Rocket scene from the weapon node.

#include "world_host_rocket.h"

#include "metatype_loader.h"
#include "navigation_loader.h"
#include "filesystem.h"
#include "retail_actor_graph.h"
#include "retail_actor_heading.h"
#include "retail_actor_scene.h"
#include "retail_audio.h"
#include "retail_camera.h"
#include "retail_collada_animator.h"
#include "retail_game_object_manager.h"
#include "retail_height.h"
#include "retail_scene_pool.h"
#include "world_host_sound.h"
#include "world_host_targets.h"
#include "world_host_weapon.h"
#include "world_session.h"

#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
#include "world_host_rocket_oracle.inc"

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}

template <class F> std::string rejection(F f) {
    try {
        f();
    } catch (const std::exception &error) {
        return error.what();
    }
    return {};
}

bool contains(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }

void launchedRows() {
    for (std::size_t i = 0; i < originalLaunchedRowsCount; ++i) {
        const auto before = originalLaunchedRows[2 * i], after = originalLaunchedRows[2 * i + 1];
        require(retailCharacterOnRocketLaunched(before) == after,
                "Character::onRocketLaunched row " + std::to_string(i) + " differs from the original");
    }
    std::cout << originalLaunchedRowsCount << " original Character::onRocketLaunched rows matched\n";
}

// ---- owners
b2AABB bounds() {
    b2AABB value;
    value.lowerBound.Set(-2000, -2000);
    value.upperBound.Set(2000, 2000);
    return value;
}
struct Terrain {
    CityMesh mesh;
    CityNavigation nav;
    Terrain() {
        mesh.positions = {{0, 0, 10}, {100, 0, 10}, {0, 100, 10}};
        mesh.buffers.push_back({"", {0, 1, 2}});
        nav.buffers.resize(1);
        for (std::size_t i = 0; i < 8; ++i)
            nav.buffers[0].neighbors[i] = {std::uint16_t(i < 6 ? UINT16_MAX : 0)};
        nav.buffers[0].roadFlags = {0};
        nav.buffers[0].overlaps.resize(1);
        nav.cliffVertexKeys.resize(6);
        nav.materialBuffers.fill(0);
    }
};
struct Media final : RetailMediaBackend {
    std::vector<std::string> rows;
    const RetailAudio *audio = nullptr;
    void playBig(unsigned id, float, bool loop) override {
        rows.push_back("playBig " + std::to_string(id) + (loop ? " loop" : "") +
                       (audio && audio->unknown140() ? " u140" : ""));
    }
    void setVolumeBig(unsigned id, float) override { rows.push_back("setVolumeBig " + std::to_string(id)); }
    void stopBig(unsigned id) override { rows.push_back("stopBig " + std::to_string(id)); }
    void stopAll() override { rows.push_back("stopAll"); }
    void setPitch(unsigned, float) override { throw std::logic_error("no pitch"); }
    bool mediaPlaying(int) const override { return false; }
    bool playing(unsigned) const override { return false; }
    float volume(unsigned) const override { return 0; }
    void pump() override {}
};
std::vector<std::string> soundNames() {
    std::vector<std::string> names;
    for (int id = 0; id < 274; ++id)
        names.push_back((id < 53 ? "m_track_" : "sfx_") + std::to_string(id) + "_wav");
    return names;
}
struct StrictWeaponSound final : RetailWorldWeaponSound {
    void playWeaponSound(std::int32_t) override { throw std::logic_error("K12 weapon sound (test: none)"); }
};
struct StrictCombat final : RetailPlayerCombatSource {
    RetailCharacterCombatContext playerCombat(RetailTargetEntity &) override {
        throw std::logic_error("K05 Player combat view (test: none)");
    }
};
struct LevelHosts final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    RetailCharacterTarget &player() override { throw std::logic_error("No Player (test)."); }
    RetailLevelObjectLock &lock() override { throw std::logic_error("No Lock (test)."); }
    void removeChild(RetailActorScene &, RetailActorScene &) override { throw std::logic_error("No highlight."); }
};
struct NoCreators final : RetailGameObjectFactory {
    [[noreturn]] static void other() { throw std::logic_error("No derived creator in this test."); }
    std::shared_ptr<RetailLevelObject> createVehicle(RetailLevelObjectWorld &, RetailVehicleRecord) override { other(); }
    std::shared_ptr<RetailLevelObject> createWeapon(RetailLevelObjectWorld &, RetailWeaponRecord) override { other(); }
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
// Explosion (K15) is another cluster's: Rocket(int) reaches only Explosion::loadExplosion.
struct Explosion final : RetailExplosionHost {
    int loads = 0;
    [[noreturn]] static void k15(const char *what) { throw std::logic_error(std::string("K15 ") + what + " (test: none)"); }
    std::vector<RetailEffectObject> queryOwners(float, float, float, float) override { k15("queryOwners"); }
    RetailEffectPoint objectPosition(RetailEffectObject) override { k15("objectPosition"); }
    void objectApplyDamage(RetailEffectObject, std::int32_t, RetailEffectObject, bool) override { k15("objectApplyDamage"); }
    std::int32_t objectCategory(RetailEffectObject) override { k15("objectCategory"); }
    std::uint32_t objectFlags240(RetailEffectObject) override { k15("objectFlags240"); }
    std::int32_t objectHealth(RetailEffectObject) override { k15("objectHealth"); }
    std::uint32_t objectFlags4(RetailEffectObject) override { k15("objectFlags4"); }
    void storeObjectFlags4(RetailEffectObject, std::uint32_t) override { k15("storeObjectFlags4"); }
    void *objectSceneNode(RetailEffectObject) override { k15("objectSceneNode"); }
    void *objectShadowNode(RetailEffectObject) override { k15("objectShadowNode"); }
    bool objectIsPlayer(RetailEffectObject) override { k15("objectIsPlayer"); }
    RetailEffectObject lockTarget() override { k15("lockTarget"); }
    void lockClearTarget() override { k15("lockClearTarget"); }
    void setNodeVisible(void *, bool) override { k15("setNodeVisible"); }
    void loadExplosion(RetailExplosionGlobals &) override { ++loads; }
    void setNodePosition(void *, const RetailEffectPoint &) override { k15("setNodePosition"); }
    void updateNodeAbsolutePosition(void *, bool) override { k15("updateNodeAbsolutePosition"); }
    void setMaterialFlag(void *, std::uint32_t, bool) override { k15("setMaterialFlag"); }
    bool restartExplosionTimeline(void *) override { k15("restartExplosionTimeline"); }
};

struct World {
    ResourceFileSystem files;
    CityMetatypeCatalog metatypes;
    RetailActorGraph graph;
    RetailDeviceTimer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    RetailColladaAnimatorDatabase animators{files};
    RetailColladaSceneFactory gameFactory{files, animators, RetailColladaSceneFactory::Kind::gameFactory};
    LevelHosts levelHosts;
    NoCreators creators;
    std::unique_ptr<RetailGameObjectManager> manager;
    Terrain terrainData;
    RetailHeightTerrain terrain{terrainData.mesh, terrainData.nav};
    b2World physics{bounds(), b2Vec2(0, 0), true};
    Media *media;
    RetailAudio audio;
    RetailWorldSound sound{RetailWorldSoundOwners{
        audio, []() -> RetailWorldHud & { throw std::logic_error("K11 (test: none)"); }, [] { return false; },
        []() -> RetailWorldVehicleScene & { throw std::logic_error("K08 (test: none)"); }}};
    StrictWeaponSound weaponSound;
    StrictCombat combat;
    RetailWorldWeaponOwners weaponOwners{
        files, graph, animators, gameFactory, timer, tables, weaponSound, combat,
        []() -> RetailWorldHud & { throw std::logic_error("K11 CHudManager (test: none)"); },
        []() -> RetailWorldAchievements & { throw std::logic_error("K13 AchievementManager (test: none)"); },
        []() -> RetailBulletTraceManager * { return nullptr; }, []() -> RetailPlayerObject * { return nullptr; },
        []() -> RetailPlayerTargetHost * { return nullptr; }};
    RetailWorldWeaponHost weaponHost{weaponOwners};
    bool terrainReady = true;
    RetailWorldRocketHost host{RetailWorldRocketOwners{
        weaponHost, physics, tables, sound, [this]() { return terrainReady ? &terrain : nullptr; },
        []() -> RetailPlayerObject * { return nullptr; }}};
    RetailExplosionGlobals explosion;
    Explosion explosionHost;
    std::unique_ptr<RetailRocketObjectWorld> rocketWorld;

    World(const std::filesystem::path &directory, bool assets)
        : files(directory), media(nullptr), audio(soundNames(), makeMedia()) {
        media->audio = &audio;
        tables.setup();
        if (assets)
            metatypes = loadCityMetatypeCatalog(files);
        manager = std::make_unique<RetailGameObjectManager>(RetailGameObjectManagerOwners{
            tables, metatypes, pools, graph, levelHosts, levelHosts, gameFactory, creators});
        rocketWorld.reset(new RetailRocketObjectWorld{manager->world(), gameFactory, physics, explosion, explosionHost, host});
    }
    std::unique_ptr<RetailMediaBackend> makeMedia() {
        auto m = std::make_unique<Media>();
        media = m.get();
        return m;
    }
    // new Rocket(12) + Rocket::Load without a Player: the original NULL owner dereference after
    // `new PhysicAttributes(1, NULL)` (Rocket::Load 0x32fb6a). The object keeps its scene and physics.
    std::shared_ptr<RetailRocketObject> rocket(const CityGameObjectBasic &basic) {
        const auto loads = explosionHost.loads;
        auto object = std::make_shared<RetailRocketObject>(*rocketWorld);
        require(explosionHost.loads == loads + 1 && object->owner() == nullptr,
                "Rocket(int): Explosion::loadExplosion, owner GetPlayer() = NULL");
        const auto error = rejection([&] { object->load(RetailRocketRecord{basic, {1, 2, 3, 4, 5, 6}}); });
        require(contains(error, "without an owner") && object->physics() != nullptr,
                "Rocket::Load without a Player stops at the owner after new PhysicAttributes: " + error);
        return object;
    }
};

CityGameObjectBasic syntheticBasic() {
    CityGameObjectBasic b{};
    b.objectType = 12;
    b.name = "rocket";
    b.objectFields = {0, 2, 0, -1};
    b.position = {10.f, 20.f, 30.f};
    b.scale = {1.f, 1.f, 1.f};
    return b;
}

void physicsRows(World &w) {
    auto &h = w.host;
    require(h.rocketOwner() == nullptr, "GetPlayer() before step 9: NULL owner");
    auto rocket = w.rocket(syntheticBasic());
    auto &physics = h.physics(*rocket, "test");
    const auto *identity = &physics.ownerIdentity();
    require(h.rocketOfOwner(*identity) == rocket.get(), "the PhysicsBodyData owner identity names the Rocket");

    // getIndex: the s_PoolID entry, unique per PhysicAttributes of the terrain context.
    RetailFollowCameraPhysics twin(w.terrain, w.physics);
    require(h.physicsIndex(*rocket) == physics.attributes().groupIndex() - 1 &&
                h.physicsIndex(*rocket) + 1 != twin.groupIndex(),
            "PhysicAttributes::getIndex: the pool index (group index - 1)");

    // SetPhysicInfo(owner PhysicInfo[0], 0) then GetHeight(p, 0, false): the FollowCamera's
    // PhysicAttributes(1, NULL) (OG-173 ownerHeight) is the same pair of calls.
    RetailHeightController owner(w.terrain, w.physics, 1, nullptr, nullptr);
    owner.initializeSelected(0, {0, 0}, {10, 10, 77});
    const std::vector<RetailEffectPoint> points{{10, 10, 77}, {20, 30, 0}, {50, 40, 500}, {1, 1, -5}};
    for (const auto &p : points) {
        h.copyPhysicInfo(*rocket, owner);
        const auto native = h.groundHeight(*rocket, p);
        const auto expected = twin.ownerHeight(owner.state(0), p);
        require(native == expected, "GetHeight(p, 0, false) after SetPhysicInfo differs from PhysicAttributes(1, NULL)");
    }
    // OG-644: the Rocket's PhysicAttributes jump state: SetCurrentJumpShape's ramp raises GetHeight(p, 0, false).
    {
        RetailPhysicsBodyData ramp{nullptr, std::nullopt, {400, 400, 600, 600}, true, 9};
        b2BodyDef definition;
        definition.position.Set(0.3f, 0.3f);
        definition.userData = &ramp;
        b2PolygonDef box;
        box.SetAsBox(0.5f, 0.5f);
        auto *body = w.physics.CreateBody(&definition);
        h.copyPhysicInfo(*rocket, owner);
        const RetailEffectPoint p{10, 10, 77};
        const auto ordinary = h.groundHeight(*rocket, p);
        physics.jumpController().setCurrentShape(*body->CreateShape(&box));
        w.physics.DestroyBody(body);
        require(ordinary < 400 && std::abs(h.groundHeight(*rocket, p) - 460) < 0.01f && identity->currentJumpState == 1,
                "GetHeight composes the Rocket's ramp");
        require(h.groundHeight(*rocket, {10, 10, 5000}) < 400 && !physics.jumpController().state().enabled &&
                    h.groundHeight(*rocket, p) == ordinary,
                "a query 1500 cm from the ramp drops it");
    }

    // SetIsOnGround(0, v): PhysicInfo[0] +0x88.
    h.setIsOnGround(*rocket, 0, false);
    twin.setIsOnGround(false);
    require(!physics.attributes().state(0).onGround && !twin.info().onGround, "SetIsOnGround(0, false)");
    h.setIsOnGround(*rocket, 0, true);
    require(physics.attributes().state(0).onGround, "SetIsOnGround(0, true)");
    require(contains(rejection([&] { h.setIsOnGround(*rocket, 1, true); }), "one-slot"), "slot 1 of PhysicAttributes(1, NULL)");

    // SoundManager playEx bracketed by +140 (K12): the session's RetailWorldSound row.
    w.media->rows.clear();
    w.sound.rocketObjectPlaySound(260);
    const auto direct = w.media->rows;
    w.media->rows.clear();
    h.playSound(*rocket, 260);
    require(w.media->rows == direct, "playSound(260): RetailWorldSound::rocketObjectPlaySound");

    // A Rocket without a scene (no model): the scene rows are the original NULL +16 dereferences.
    const RetailActorHeadingQuaternion q{0, 0, 0, 1};
    for (const auto &error : {rejection([&] { h.setRotation(*rocket, q); }),
                              rejection([&] { h.updateAbsolutePosition(*rocket, false); }),
                              rejection([&] { h.setVisible(*rocket, true); }),
                              rejection([&] { h.rocketBodyData(*rocket); }),
                              rejection([&] { h.attachToWeaponNode(*rocket, &w); }),
                              rejection([&] { h.reparentToRootKeepingTransform(*rocket); })})
        require(contains(error, "NULL scene node"), "a NULL scene is refused: " + error);
    // Rocket::launch reaches PhysicAttributes::SetPhysicInfo first: without a Player there is no owner.
    require(contains(rejection([&] { rocket->launch({1, 0, 0}); }), "without an owner"),
            "Rocket::launch without an owner: the original NULL +60 dereference");
    // Rocket::Load's getSceneNodeFromUID needs the Player's current weapon.
    RetailWeapon weapon(CityWeaponMetatype{});
    require(contains(rejection([&] { h.weaponNodeFromUID(weapon, "rocket_dummy_gun-node"); }), "no Player"),
            "getSceneNodeFromUID before step 9");
    // new PhysicAttributes before LoadArrays.
    w.terrainReady = false;
    require(contains(rejection([&] { h.createPhysicAttributes(*rocket); }), "step 6"), "PhysicAttributes before step 6");
    w.terrainReady = true;

    rocket.reset(); // ~Rocket, ~LevelObject: the PhysicAttributes record leaves the registry
    require(h.rocketOfOwner(*identity) == nullptr, "a destroyed Rocket's identity names no Rocket");
    std::cout << "K16 PhysicAttributes / sound / refusal contracts passed\n";
}

void sceneRows(World &w) {
    auto &h = w.host;
    require(w.metatypes.records.size() > 126, "the retail metatype catalogue");
    const auto basic = readCityGameObjectBasic(w.metatypes.records.at(126)); // WeaponManager's Rocket
    require(basic.objectType == 12 && !basic.model.empty(), "metatype 126 is a Rocket with a scene");
    auto rocket = w.rocket(basic);
    auto *scene = rocket->sceneNode();
    require(scene && scene->root().parent() == &w.graph.root(), "Rocket::Load's LevelObject scene under the root");
    auto &root = scene->root();

    // ISceneNode vt+0xac / vt+0xd0 / vt+0x50 on the rocket scene.
    const RetailActorHeadingQuaternion q{0.f, 0.f, 0.70710677f, 0.70710677f};
    h.setRotation(*rocket, q);
    require(root.rotation() == q, "setRotation");
    h.updateAbsolutePosition(*rocket, false);
    require(rocket->getPosition() == RetailActorHeadingPoint{root.absolute()[12], root.absolute()[13], root.absolute()[14]},
            "updateAbsolutePosition: GetPosition reads the refreshed absolute translation");
    h.setVisible(*rocket, false);
    require(!root.visible(), "setVisible(false)");
    h.setVisible(*rocket, true);
    require(root.visible(), "setVisible(true)");

    // PhysicsBodyData(this, FindAMesh(sceneNode)).
    auto *mesh = root.findMesh();
    auto *data = h.rocketBodyData(*rocket);
    auto &physics = h.physics(*rocket, "test");
    require(data && data == physics.bodyData() && data->owner == &physics.ownerIdentity() && !data->jumpSurface &&
                data->heightsCm == std::array<float, 4>{0, 0, 0, 0} && !data->nodeBounds && !data->liveOwner &&
                bool(data->liveNode) == (mesh != nullptr),
            "PhysicsBodyData {Rocket, FindAMesh, 0.0f x4, 0, 0}");
    require(physics.ownerIdentity().levelCategory == w.tables.category[rocket->cachedMetatype()],
            "the owner's category is LevelObject::s_type[objectType]");
    if (mesh) {
        const auto &box = mesh->transformedBoundingBox();
        const auto z = data->liveNode->transformedBoundingBoxCm();
        require(&data->liveNode->ownerIdentity() == data->owner && z.lowerCm == box[0][2] && z.upperCm == box[1][2],
                "the node read is FindAMesh's getTransformedBoundingBox");
    }
    require(contains(rejection([&] { h.rocketBodyData(*rocket); }), "leaks its first body"), "a second launch's record");

    // Rocket::Load's attach: the RPG's rocket_dummy_gun-node (K14 getSceneNodeFromUID / addChild).
    auto *gun = w.weaponHost.constructSecondary("./gun_rpg.bdae");
    auto *dummy = w.weaponHost.sceneNodeFromUid(gun, "rocket_dummy_gun-node");
    require(dummy != nullptr, "./gun_rpg.bdae has rocket_dummy_gun-node");
    auto *dummyNode = w.weaponHost.liveNode(dummy);
    // As in production (the RPG under the Player's hand), the gun scene is in the global hierarchy, where the
    // K14 host resolves the nested Rocket scene identity (launch's addToRoot).
    w.weaponHost.addToRoot(gun);
    const auto children = dummyNode->children().size();
    h.setVisible(*rocket, false);
    h.attachToWeaponNode(*rocket, dummy);
    require(root.parent() == dummyNode && dummyNode->children().back() == &root && root.edgeGrabbed() &&
                physics.holdsSceneGrab() && root.locallyVisible(),
            "addChild under rocket_dummy_gun-node, the extra grab, setVisible(true)");

    // Rocket::launch 0x33006a..0x3300a2 under a moved, rotated, scaled gun: the cached absolute matrix
    // is copied, the scene moves to the root, and setRelativeTransformation(copy) 0x274185 makes that
    // matrix its relative one (position, quaternion(m), m.getScale(), the matrix itself, flags &= ~0x38).
    auto *gunNode = w.weaponHost.liveNode(gun);
    gunNode->setPosition({120.f, -40.f, 75.f});
    gunNode->setRotation({0.f, 0.38268343f, 0.f, 0.9238795f});
    gunNode->setScale({1.5f, 1.5f, 1.5f});
    w.weaponHost.updateAbsolutePosition(gun, true);
    const auto absolute = root.absolute();
    require(absolute != retailSceneIdentity, "the Rocket's absolute transform under the gun is not the identity");
    h.reparentToRootKeepingTransform(*rocket);
    const auto column = [&](std::size_t i) {
        const float sum =
            (absolute[i] * absolute[i] + absolute[i + 1] * absolute[i + 1]) + absolute[i + 2] * absolute[i + 2];
        return static_cast<float>(std::sqrt(static_cast<double>(sum)));
    };
    require(root.parent() == &w.graph.root() && w.graph.root().children().back() == &root && root.edgeGrabbed() &&
                dummyNode->children().size() == children,
            "getRootSceneNode()->addChild: the Rocket scene leaves rocket_dummy_gun-node for the root's end");
    require(root.position() == std::array<float, 3>{absolute[12], absolute[13], absolute[14]} &&
                root.rotation() == retailActorQuaternionFromMatrix(absolute) &&
                root.scale() == std::array<float, 3>{column(0), column(4), column(8)} &&
                (root.transformFlags() & 0x38) == 0 && root.relative() == absolute,
            "setRelativeTransformation: TRS from the copy, the copy as the relative matrix, flags &= ~0x38");
    root.updateAbsolutePosition(false);
    for (std::size_t i = 0; i < 16; ++i)
        require(std::fabs(root.absolute()[i] - absolute[i]) <= 1e-3f * (1.f + std::fabs(absolute[i])),
                "the reparented Rocket keeps its world transform under the root");

    // ~LevelObject's remove() 0x2728fd unlinks the scene from ANY parent: a Rocket destroyed while
    // attached under rocket_dummy_gun-node leaves that node.
    h.attachToWeaponNode(*rocket, dummy);
    require(root.parent() == dummyNode && dummyNode->children().size() == children + 1, "re-attached under the gun");
    const auto *identity = &physics.ownerIdentity();
    rocket.reset(); // ~LevelObject (remove, drop), then the PhysicAttributes and its grab
    require(h.rocketOfOwner(*identity) == nullptr, "a destroyed Rocket's identity names no Rocket");
    require(dummyNode->children().size() == children,
            "~LevelObject's remove() 0x2728fd unlinks the Rocket scene from rocket_dummy_gun-node");
    w.weaponHost.remove(gun);
    w.weaponHost.drop(gun);
    std::cout << "  Rocket metatype 126 (" << basic.model << (basic.node.empty() ? "" : " / " + basic.node)
              << "): scene rows, PhysicsBodyData, attach under the RPG's rocket_dummy_gun-node, launch reparent, "
                 "nested remove\n";
    std::cout << "K16 scene contracts passed\n";
}
} // namespace

int main(int argc, char **argv) {
    try {
        launchedRows();
        {
            World w(std::filesystem::current_path(), false);
            physicsRows(w);
        }
        if (argc >= 3 && std::string(argv[1]) == "--assets") {
            World w(argv[2], true);
            sceneRows(w);
        }
        std::cout << "World host rocket checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
