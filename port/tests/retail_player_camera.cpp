// OG-173: CameraManager::enterMode 0x3322bd over the canonical Player (RetailPlayerCameraHost).
//
// Original execution: port/build/reviews/OG-173/oracle/og173_oracle.py runs the ORIGINAL ARM
// CameraManager::getInstance 0x332539 (the real CameraManager ctor 0x3323d1 with the real
// FollowCamera / LockCamera / VehicleCamera / FPSCamera ctors, the real PhysicAttributes(1, NULL)
// 0x31b29d with PhysicInfo::PhysicInfo / Reset, and FollowCamera::init(NULL)), then the real
// enterMode 0x3322bd(0, player, t, flags) with the real FollowCamera::init 0x333789, getFacing,
// PhysicAttributes::SetPhysicInfo 0x31eb15 / UpdateEdgesCollisions / GetHeight 0x31ff49 /
// SetIsOnGround and AnimatableType::begin, over a Player whose vtable slots are the real
// LevelObject::GetPosition 0x31684d / GetFront 0x31782d and Character::set/getCameraOffset, whose
// +0x18 is a real PhysicAttributes(1, NULL) and whose scene node getters return the absolute matrix
// of the native context scene (this test's `--absolute` output). The Player's PhysicInfo is
// prepared by the real GetHeight(point, 0, false). One case is GS3DStuff::load's call with
// playerTest NULL, enterMode(0, NULL, 0, 0) (0x2e04b4). After the cases the real
// CameraManager::clean 0x332011 (GS3DStuff::unload) and a new getInstance run.
// retail_player_camera_original.inc holds the case inputs and the original words after every
// operation; the native run must match every word.
//
// The world-load Player fixture (World, TestPlayer: the canonical RetailPlayerObject after its
// constructor and switchContext(Context0, false)) is tests/retail_player_object.cpp's.
#define main retailPlayerObjectTestMain
#include "../tests/retail_player_object.cpp"
#undef main

#include "retail_height.h"
#include "retail_player_camera.h"

#include <functional>

namespace og173 {
#include "retail_player_camera_original.inc"

std::uint32_t word(float v) { return bits(v); }
float value(std::uint32_t w) {
    float f;
    std::memcpy(&f, &w, 4);
    return f;
}

void appendInfo(std::vector<std::uint32_t> &out, const RetailHeightState &s) {
    out.push_back(s.triangle.buffer);
    out.push_back(s.selectedNode || s.hasHeightmap ? 1u : 0u);
    out.push_back(s.triangle.indexOffset);
    for (const auto &v : s.vertices)
        for (float f : v)
            out.push_back(word(f));
    for (float f : s.normal)
        out.push_back(word(f));
    out.push_back(s.changed ? 1u : 0u);
    for (float f : s.cached)
        out.push_back(word(f));
    out.push_back(s.onGround ? 1u : 0u);
    out.push_back(s.wasOnGround ? 1u : 0u);
}
void appendTransition(std::vector<std::uint32_t> &out, const RetailCameraTransition &t) {
    for (const auto *v : {&t.start, &t.end, &t.current})
        for (float f : *v)
            out.push_back(word(f));
    out.push_back(word(t.progress));
    out.push_back(std::uint32_t(t.mode));
    out.push_back(t.interpolate ? 1u : 0u);
    out.push_back(word(t.duration));
}
// The words og173_oracle.py snapshots, in its order.
std::vector<std::uint32_t> snapshot(const RetailCameraManager &c, RetailPlayerObject &p, bool physics) {
    std::vector<std::uint32_t> out;
    const auto &n = c.node;
    for (const auto *v : {&n.position, &n.target, &n.up})
        for (float f : *v)
            out.push_back(word(f));
    out.push_back(word(n.fov));
    out.push_back(word(n.nearValue));
    out.push_back(word(n.farValue));
    out.push_back(c.touch);
    out.push_back(std::uint32_t(c.target));
    out.push_back(std::uint32_t(c.mode));
    out.push_back(std::uint32_t(c.currentKind));
    out.push_back(c.lastTapTime);
    appendTransition(out, c.positionTransition);
    appendTransition(out, c.targetTransition);
    for (bool b : {c.touchScreenInputs, c.used, c.dragging, c.released})
        out.push_back(b ? 1u : 0u);
    const auto &f = c.follow;
    for (const auto *v : {&f.position, &f.lookAt})
        for (float x : *v)
            out.push_back(word(x));
    out.push_back(std::uint32_t(f.owner));
    out.push_back(f.resynchronize ? 1u : 0u);
    out.push_back(word(f.previousHeight));
    out.push_back(word(f.yawRate));
    out.push_back(word(f.pitchRate));
    appendInfo(out, p.characterPhysics()->actor().heightController().state(0));
    if (physics) {
        for (float x : p.cameraOffset)
            out.push_back(word(x));
        appendInfo(out, c.follow.physics->info());
    }
    return out;
}

void placeScene(RetailPlayerObject &p, const std::array<std::uint32_t, 7> &trs) {
    auto &root = p.sceneNode()->root();
    root.setRotation({value(trs[0]), value(trs[1]), value(trs[2]), value(trs[3])});
    root.setPosition({value(trs[4]), value(trs[5]), value(trs[6])});
    root.updateAbsolutePosition(false);
}

struct Fixture {
    World w;
    std::shared_ptr<TestPlayer> player;
    Fixture() {
        w.weapons.init();
        player = std::make_shared<TestPlayer>(w.playerWorld, w.physicsWorld, w.lines);
        w.player = player.get();
        w.charHost.playerCharacter = player.get();
        player->switchContext(0, false); // world-load step 9
        w.lines.clear();
    }
};

std::string mismatch(const std::vector<std::uint32_t> &got, const std::uint32_t *expected, std::size_t count) {
    if (got.size() != count)
        return "word count " + std::to_string(got.size()) + " (original " + std::to_string(count) + ")";
    for (std::size_t i = 0; i < count; ++i)
        if (got[i] != expected[i])
            return "word " + std::to_string(i) + " = " + hx(got[i]) + " (original " + hx(expected[i]) + ")";
    return {};
}

std::size_t replayOriginal() {
    Fixture f;
    auto shared = std::shared_ptr<RetailPlayerObject>(f.player);
    RetailCameraManager camera; // CameraManager::getInstance (the ctor)
    RetailPlayerCameraHost host(camera, shared);
    auto &height = f.player->characterPhysics()->actor().heightController();
    std::size_t compared = 0;
    // The ctor snapshot: the FollowCamera attributes are bound by the first enterPlayerMode.
    auto ctor = snapshot(camera, *f.player, false);
    auto error = mismatch(ctor, originalCtorWords, std::size(originalCtorWords));
    require(ctor.size() + 3 + originalPhysicsWords == originalSnapshotWords, "snapshot layout");
    require(error.empty(), "CameraManager ctor: " + error);
    compared += ctor.size();
    std::shared_ptr<RetailPlayerObject> noPlayer; // GS3DStuff::playerTest NULL
    RetailPlayerCameraHost nullHost(camera, noPlayer);
    for (std::size_t i = 0; i < std::size(originalCases); ++i) {
        const auto &oc = originalCases[i];
        if (!oc.player) {
            nullHost.enterPlayerMode(); // the world-load call with a NULL owner
            const auto words = snapshot(camera, *f.player, true);
            error = mismatch(words, oc.words, originalSnapshotWords);
            require(error.empty(), "case " + std::to_string(i) + " (NULL playerTest): " + error);
            compared += words.size();
            continue;
        }
        placeScene(*f.player, oc.scene);
        if (oc.preload)
            (void)height.height({value(oc.point[0]), value(oc.point[1]), value(oc.point[2])}, 0, false);
        if (oc.transition == 0 && oc.flags == 0)
            host.enterPlayerMode(); // the world-load call (session cameraEnterPlayerMode)
        else
            camera.enterMode(host, 0, retailPlayerCameraObject, value(oc.transition), oc.flags);
        const auto words = snapshot(camera, *f.player, true);
        error = mismatch(words, oc.words, originalSnapshotWords);
        require(error.empty(), "case " + std::to_string(i) + ": " + error);
        compared += words.size();
    }
    // GS3DStuff::unload: CameraManager::clean, then the next load's getInstance.
    const int slot = camera.follow.physics->groupIndex();
    camera.clean();
    const auto cleaned = snapshot(camera, *f.player, false);
    error = mismatch(cleaned, originalCleanWords, std::size(originalCleanWords));
    require(error.empty(), "after CameraManager::clean: " + error);
    compared += cleaned.size();
    require(!camera.follow.physics, "clean releases FollowCamera +0x24");
    host.enterPlayerMode();
    require(camera.follow.physics->groupIndex() == slot,
            "the next FollowCamera +0x24 takes the pool slot clean released (as in the original)");
    camera.clean();
    return compared;
}

// Native-only checks of the host binding and the original NULL dereferences.
void nativeHostChecks() {
    {
        // The heightmap path: the Player's PhysicInfo on the fixture triangle (height 10 cm).
        Fixture f;
        auto shared = std::shared_ptr<RetailPlayerObject>(f.player);
        RetailCameraManager camera;
        RetailPlayerCameraHost host(camera, shared);
        auto &height = f.player->characterPhysics()->actor().heightController();
        height.initializeSelected(0, {0, 0}, {10.f, 20.f, 0.f});
        placeScene(*f.player, {word(0.f), word(0.f), word(0.f), word(1.f), word(30.f), word(40.f), word(55.f)});
        host.enterPlayerMode();
        const auto &info = camera.follow.physics->info();
        const auto &owner = height.state(0);
        require(info.triangle.buffer == owner.triangle.buffer && info.triangle.indexOffset == owner.triangle.indexOffset &&
                    info.selectedNode == owner.selectedNode && info.hasHeightmap && info.vertices == owner.vertices &&
                    info.normal == owner.normal && !info.onGround && !info.wasOnGround,
                "SetPhysicInfo copies the Player's PhysicInfo[0] into FollowCamera +0x24");
        RetailHeightController reference(height.terrainContext(), height.physicsWorld(), 1);
        reference.setGroundState(0, false); // FollowCamera's ctor tail, before the copy
        reference.setPhysicInfo(owner, 0);
        const float expected = reference.height({30.f, 40.f, 55.f}, 0, false);
        require(expected == 10.f && camera.follow.previousHeight == expected &&
                    camera.follow.lookAt[2] == expected + 180.f && camera.follow.position[2] == 55.f + 150.f,
                "FollowCamera::init's GetHeight on the copied heightmap state");
        require(camera.follow.physics->groupIndex() != height.groupIndex(),
                "FollowCamera +0x24 has its own PhysicAttributes pool slot");
        // A second world-load call keeps the bound attributes (getInstance returns the same
        // CameraManager).
        auto *bound = camera.follow.physics.get();
        host.enterPlayerMode();
        require(camera.follow.physics.get() == bound, "the FollowCamera attributes are bound once");
        bool threw = false;
        try {
            camera.bindFollowPhysics(retailPlayerFollowCameraPhysics(*f.player));
        } catch (const std::logic_error &) {
            threw = true;
        }
        require(threw, "a second bindFollowPhysics throws");
        require(host.identity(*f.player) == retailPlayerCameraObject, "the Player's camera identity");
        Bystander other;
        threw = false;
        try {
            (void)host.identity(other);
        } catch (const std::logic_error &) {
            threw = true;
        }
        require(threw, "an object other than the Player has no camera identity");
        for (const auto &call : std::vector<std::function<void()>>{
                 [&] { host.velocityDirection(0); }, [&] { host.speed(0); }, [&] { host.vehicleCameraEnter(0); },
                 [&] { host.fpsEnter(0); }, [&] { host.menuConsumedCursors(); }, [&] { host.lrand48(); },
                 [&] { host.setListener({}, {}, {}); }, [&] { host.cameraShakeTimer(); }}) {
            threw = false;
            try {
                call();
            } catch (const std::logic_error &) {
                threw = true;
            }
            require(threw, "a callee without an owner in the Player camera host throws");
        }
    }
    {
        // GS3DStuff::playerTest NULL before any binding: enterMode(0, NULL, 0, 0) runs the
        // owner-NULL init branch; its SetIsOnGround tail is applied when the attributes are bound,
        // so the later Player call leaves the original's ground flags (onGround 0, wasOnGround 0:
        // the ctor tail, the NULL-owner tail, then the Player init tail).
        std::shared_ptr<RetailPlayerObject> none;
        RetailCameraManager camera;
        RetailPlayerCameraHost host(camera, none);
        host.enterPlayerMode();
        require(camera.mode == 0 && camera.target == retailCameraNull &&
                    camera.currentKind == RetailCameraKind::follow && camera.follow.owner == retailCameraNull &&
                    !camera.follow.resynchronize && !camera.follow.physics && camera.follow.groundTailPending &&
                    camera.positionTransition.progress == 0.f && camera.positionTransition.duration == 0.f,
                "enterMode(0, NULL, 0, 0): the owner-NULL branch");
        {
            Fixture f;
            std::shared_ptr<RetailPlayerObject> slot = f.player;
            RetailPlayerCameraHost playerHost(camera, slot);
            playerHost.enterPlayerMode();
            const auto &info = camera.follow.physics->info();
            require(!camera.follow.groundTailPending && !info.onGround && !info.wasOnGround,
                    "the held NULL-owner tail is applied at the binding");
            camera.clean(); // before the world's terrain
        }
        World w;
        w.weapons.init();
        auto player = std::make_shared<TestPlayer>(w.playerWorld, w.physicsWorld, w.lines);
        std::shared_ptr<RetailPlayerObject> slot = player;
        RetailPlayerCameraHost noScene(camera, slot);
        std::string message;
        try {
            noScene.enterPlayerMode();
        } catch (const std::runtime_error &e) {
            message = e.what();
        }
        require(message == "LevelObject position requires its current scene.",
                "enterPlayerMode before switchContext reaches GetPosition without a scene");
        camera.clean(); // the binding above lives in w's terrain context
    }
}

// The lifetime contract: one application CameraManager across two world loads in sequence, with
// GS3DStuff::unload's CameraManager::clean at each teardown, and both destruction orders of the
// last world and the manager (run under the Debug heap / iterator checks too).
void lifetimeChecks() {
    auto camera = std::make_unique<RetailCameraManager>();
    {
        auto first = std::make_unique<Fixture>();
        std::shared_ptr<RetailPlayerObject> slot = first->player;
        RetailPlayerCameraHost host(*camera, slot);
        host.enterPlayerMode();
        require(camera->follow.physics->inContext(first->player->characterPhysics()->actor().heightController()),
                "world 1 binds FollowCamera +0x24 in its context");
        // A second world while world 1's attributes are still bound (no clean): rejected.
        auto second = std::make_unique<Fixture>();
        std::shared_ptr<RetailPlayerObject> slot2 = second->player;
        RetailPlayerCameraHost host2(*camera, slot2);
        bool threw = false;
        try {
            host2.enterPlayerMode();
        } catch (const std::logic_error &) {
            threw = true;
        }
        require(threw, "attributes of a previous world are not reused");
        slot2.reset(); // the Player before its world
        second.reset();
        camera->clean(); // GS3DStuff::unload of world 1, then world 1 is destroyed
    }
    {
        auto world = std::make_unique<Fixture>();
        std::shared_ptr<RetailPlayerObject> slot = world->player;
        RetailPlayerCameraHost host(*camera, slot);
        host.enterPlayerMode();
        auto &height = world->player->characterPhysics()->actor().heightController();
        require(camera->follow.physics->inContext(height) && camera->follow.owner == retailPlayerCameraObject,
                "world 2 binds new attributes");
        // World 2 destroyed after its clean; the manager outlives it.
        camera->clean();
        slot.reset(); // the Player before its world
        world.reset();
        require(!camera->follow.physics, "no attributes outlive their world");
    }
    {
        // The other order: the manager is destroyed while the world (terrain) is still alive;
        // ~RetailHeightController returns the slot to the living terrain pool.
        auto world = std::make_unique<Fixture>();
        std::shared_ptr<RetailPlayerObject> slot = world->player;
        {
            RetailPlayerCameraHost host(*camera, slot);
            host.enterPlayerMode();
        }
        const int group = camera->follow.physics->groupIndex();
        camera.reset();
        auto &height = world->player->characterPhysics()->actor().heightController();
        RetailHeightController reuse(height.terrainContext(), height.physicsWorld(), 1);
        require(reuse.groupIndex() == group, "the destroyed manager released its pool slot");
    }
}

// `--absolute qx qy qz qw px py pz` (float words, hex): the Player context scene's absolute matrix
// after setRotation / setPosition / updateAbsolutePosition, the scene getter input of the oracle.
int absolute(char **argv) {
    std::array<std::uint32_t, 7> trs{};
    for (std::size_t i = 0; i < 7; ++i)
        trs[i] = std::uint32_t(std::stoul(argv[i], nullptr, 16));
    Fixture f;
    placeScene(*f.player, trs);
    const auto &m = f.player->sceneNode()->root().absolute();
    for (std::size_t i = 0; i < 16; ++i)
        std::cout << hx(word(m[i])) << (i == 15 ? '\n' : ' ');
    return 0;
}
} // namespace og173

int main(int argc, char **argv) {
    if (argc == 9 && std::string(argv[1]) == "--absolute")
        return og173::absolute(argv + 2);
    try {
        const auto words = og173::replayOriginal();
        og173::nativeHostChecks();
        og173::lifetimeChecks();
        std::cout << "retail_player_camera: " << std::size(og173::originalCases) << " original enterMode cases, "
                  << words << " words matched (with CameraManager::clean); native host and lifetime checks passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "retail_player_camera: " << e.what() << '\n';
        return 1;
    }
}
