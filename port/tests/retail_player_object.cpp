// OG-158 canonical Player. Every original execution case (ORIGINAL ARM PlayerTest::Update, move,
// updateAnim, setAnim, switchAnim, Character::setAnimation / getSpecificAnimation and real
// Irrlicht scene nodes, run under unicorn by port/build/reviews/OG-158/tools/og158_cases.py over
// scripted multi-frame input) is replayed against the native RetailPlayerObject: the projected
// ordered calls through the required-interface / observer / virtual boundaries and the state line
// after every frame must hash to the original digest (FNV-1a 64 over the same text).
#include "retail_player_object.h"

#include "retail_actor_graph.h"
#include "retail_actor_scene.h"
#include "retail_world_load.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OriginalFrame {
    std::int32_t time, keys, ended, cinematic, pre, scene;
};
struct OriginalPlayerCase {
    std::vector<std::int32_t> params;
    std::vector<std::int32_t> rand;
    std::vector<OriginalFrame> frames;
    std::size_t lines;
    std::uint64_t digest;
};
#include "retail_player_object_original.inc"

enum Param {
    pFlags240, pAnim, pMaterial, pWater, pWeaponType, pClip, pWeaponFlags, pCinematic, pU308, pU336, pU332,
    pU388, pMul, pContext212, pHealth, pCombatSwitch, pUnknown260, pCar372, pVehicle, pNear312, pImmobilized,
    pCursor
};

using Lines = std::vector<std::string>;
void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
std::string hx(std::uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "%08x", v);
    return b;
}
std::uint32_t bits(float f) {
    std::uint32_t v;
    std::memcpy(&v, &f, 4);
    return v;
}
float real(std::int32_t v) {
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}
std::string fb(float f) { return hx(bits(f)); }
std::string vecs(const std::array<float, 3> &v) { return fb(v[0]) + "," + fb(v[1]) + "," + fb(v[2]); }

std::shared_ptr<const RetailActorSceneSource> sourceFixture() {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "char_pthug.bdae";
    CityMaterial value;
    m.materialCatalog = {{"material", value}};
    CityMesh mesh;
    mesh.name = "body";
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    mesh.buffers.push_back({"symbol", {0, 1, 2}});
    mesh.rawBoundsCm = RetailSkinBoundingBox{{{-1, -1, -1}, {1, 1, 1}}};
    m.meshes.push_back(mesh);
    CityNode node{};
    node.name = "body-node";
    node.parent = -1;
    node.rotation = {0, 0, 0, 1};
    node.scale = {1, 1, 1};
    node.geometry.push_back({"", "body", {{"", "", 0}}});
    node.instances.push_back({3, 0, "", "body", false});
    m.nodes.push_back(node);
    m.visualScenes.push_back({"visual", "visual", 0, 1});
    return result;
}

struct Timer final : RetailScenePoolTimer {
    std::uint32_t now = 1000;
    std::uint32_t getRealTime() override { return now; }
};
struct Factory final : RetailLevelObjectFactory {
    std::shared_ptr<const RetailActorSceneSource> source = sourceFixture();
    std::shared_ptr<RetailActorScene> constructScene(const std::string &) override {
        return std::make_shared<RetailActorScene>(source);
    }
    std::shared_ptr<RetailActorScene> constructNode(const std::string &, const std::string &) override {
        return std::make_shared<RetailActorScene>(source);
    }
};
struct Lock final : RetailLevelObjectLock {
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override {}
    bool targets(const RetailTargetEntity &) override { return false; }
};
struct Bystander final : RetailTargetEntity {
    RetailActorHeadingPoint getPosition() override { return {}; }
    std::int32_t levelCategory() override { return 8; }
};
struct LevelHosts final : RetailLevelObjectTargetHost, RetailLevelObjectHighlightHost {
    Lock lockOwner;
    std::shared_ptr<Bystander> bystander = std::make_shared<Bystander>();
    RetailCharacterTarget bystanderTarget{*bystander};
    RetailCharacterTarget &player() override { return bystanderTarget; }
    RetailLevelObjectLock &lock() override { return lockOwner; }
    void removeChild(RetailActorScene &, RetailActorScene &) override {}
};
[[noreturn]] void notReached(const char *what) { throw std::logic_error(std::string("not reached: ") + what); }

struct CharHost final : RetailCharacterHost {
    RetailCharacter *playerCharacter = nullptr;
    RetailCharacter *player() override { return playerCharacter; }
    bool inCinematic() override { return false; } // side-effect-free guard read (CHARACTER.md)
    void playSound(std::int32_t) override { notReached("Character playSound"); }
    void activateLockBillboard() override { notReached("lock billboard"); }
    void recordDeath(RetailCharacter &) override { notReached("recordDeath"); }
    void raiseNpcEvent(std::int32_t, RetailCharacter &) override { notReached("EvNPC"); }
    void raisePlayerEvent(std::int32_t) override { notReached("EvPlayer"); }
    void showBloodPuddle(RetailCharacter &, const RetailActorHeadingPoint &) override { notReached("puddle"); }
    void reloadRocket(RetailWeapon &) override { notReached("reloadRocket"); }
};
struct Random final : RetailRandomPositionSource {
    std::int32_t lrand48() noexcept override { std::terminate(); }
};
struct ReloadSound final : RetailWeaponReloadSound {
    void playReloadSound(RetailWeapon &) override { notReached("reload sound"); }
};
struct Lifetime final : RetailGameObjectLifetime {
    void preflightDestroy(RetailGameObjectListEntity &) override {}
    void destroy(RetailGameObjectListEntity &) noexcept override {}
    RetailGameObjectListEntity *createFromMetatype(std::int32_t) override { notReached("createFromMetatype"); }
};
CityMetatypeCatalog catalogue() {
    CityMetatypeCatalog result;
    result.records.resize(255);
    return result;
}
struct Terrain {
    CityMesh mesh;
    CityNavigation nav;
    Terrain() {
        mesh.positions = {{0, 0, 10}, {100, 0, 10}, {0, 100, 10}};
        mesh.buffers.push_back({"", {0, 1, 2}});
        nav.buffers.resize(1);
        for (size_t i = 0; i < 8; ++i)
            nav.buffers[0].neighbors[i] = {uint16_t(i < 6 ? UINT16_MAX : 0)};
        nav.buffers[0].roadFlags = {0};
        nav.buffers[0].overlaps.resize(1);
        nav.cliffVertexKeys.resize(6);
        nav.materialBuffers.fill(0);
    }
};
b2AABB worldBounds() {
    b2AABB value;
    value.lowerBound.Set(-2000, -2000);
    value.upperBound.Set(2000, 2000);
    return value;
}
struct TestPhysics final : RetailCharacterPhysics {
    using RetailCharacterPhysics::RetailCharacterPhysics;
    void resetPhysicInfo() override { notReached("ResetPhysicInfo"); }
};

// Weapons: the manager's ten Weapon states with the configured current weapon's scalars.
struct WeaponSelf final : RetailWeaponSelf {
    RetailWeaponNode sceneNode() override { return nullptr; }
    std::uint32_t flags4() override { return 0; }
    RetailLevelObject *levelObject() override { return nullptr; }
};
struct WeaponHost final : RetailWeaponHost {
    std::uint32_t realTime() override { return 0; }
    void playSound(std::int32_t) override { notReached("weapon sound"); }
    void recordWeapon(std::int32_t, bool) override {}
    void toggleWeaponSelector(bool) override {}
    void launchRocket(RetailLevelObject *, const RetailWeaponPoint &) override { notReached("launch"); }
    void playBulletTrace(const RetailWeaponPoint &, const RetailWeaponPoint &, bool, const RetailWeaponPoint &) override {
        notReached("trace");
    }
    RetailWeaponPoint muzzleOrigin(RetailWeaponNode) override { notReached("muzzle"); }
    void setPhotoTaken() override { notReached("photo"); }
    void setVisible(RetailWeaponNode, bool) override { notReached("weapon visible"); }
    void addChild(RetailWeaponNode, RetailWeaponNode) override { notReached("addChild"); }
    void removeAll(RetailWeaponNode) override { notReached("removeAll"); }
    void remove(RetailWeaponNode) override { notReached("remove"); }
    void updateAbsolutePosition(RetailWeaponNode, bool) override { notReached("update"); }
    void drop(RetailWeaponNode) override { notReached("drop"); }
    RetailWeaponNode sceneNodeFromUid(RetailWeaponNode, std::string_view) override { notReached("uid"); }
    std::optional<RetailWeaponTimeline> firstTimeline(RetailWeaponNode) override { notReached("timeline"); }
    void setLoop(RetailWeaponTimeline, bool) override { notReached("loop"); }
    void jumpToStart(RetailWeaponTimeline) override { notReached("jump"); }
    void jumpToEnd(RetailWeaponTimeline) override { notReached("jump"); }
    void setFlashCallback(RetailWeaponTimeline, RetailWeaponNode) override { notReached("flash"); }
    RetailWeaponNode constructFlash(const std::string &) override { notReached("flash"); }
    RetailWeaponNode constructSecondary(const std::string &) override { notReached("secondary"); }
    void setMaterialFlag(RetailWeaponNode, std::uint32_t, bool) override { notReached("material"); }
    void addToRoot(RetailWeaponNode) override { notReached("root"); }
};
struct WeaponObjects final : RetailWeaponObjects {
    WeaponSelf self;
    WeaponHost &host;
    std::vector<std::unique_ptr<RetailWeaponState>> owned;
    explicit WeaponObjects(WeaponHost &h) : host(h) {}
    RetailWeaponState *createWeapon(std::int32_t) override {
        owned.push_back(std::make_unique<RetailWeaponState>(self, host, *this));
        CityWeaponMetatype fists{"Fists", 0, 0, 0, 0, 0, "", false, false, 0, 0, 0};
        owned.back()->loadScalars(fists);
        return owned.back().get();
    }
    RetailLevelObject *createRocket() override { notReached("rocket"); }
    void addGameObjectOfType(RetailLevelObject *) override { notReached("addGameObjectOfType"); }
    void destroyWeapon(RetailWeaponState &) override {}
};
struct ManagerHost final : RetailWeaponManagerHost {
    void toggleWeaponSelector(bool) override {}
    std::uint32_t playerFlags240() override { notReached("flags240"); }
    bool playerVehicle() override { notReached("vehicle"); }
    std::int32_t playerContextArmor(std::int32_t) override { notReached("armor"); }
    RetailWeaponNode playerSceneNode() override { notReached("scene"); }
    RetailWeaponNode characterSceneNode(const void *) override { return nullptr; }
};

// The bindAnimation result over the Player's own clock: the existing binding over a fixture
// actor (one root bone "Bip01-node") and its global-root shadow subtree.
struct AnimationScene final : RetailActorAnimationSceneHost {
    CityScene model;
    RetailActorSceneNode &shadowNode;
    int actor = 1, root = 2, mesh = 4;
    explicit AnimationScene(RetailActorSceneNode &shadow) : shadowNode(shadow) {
        CityNode n{};
        n.name = "Bip01-node";
        n.parent = -1;
        model.nodes.push_back(n);
        n.name = "shadow-node";
        model.nodes.push_back(n);
    }
    const CityScene &sourceModel() const override { return model; }
    const void *actorInstance() const override { return &actor; }
    void constructAnimator(std::string_view) override {}
    bool hasSharedTimeline() const override { return true; }
    void retainAnimatorTimeline(const std::array<std::int32_t, 7> &) override {}
    void clearAnimatorTimeline() override {}
    void bindAnimatorToActor() override {}
    void releaseAnimatorReference() override {}
    const void *findNodeByUID(std::string_view uid) override {
        if (uid == "Bip01-node")
            return &root;
        if (uid == "shadow-node")
            return &shadowNode;
        return nullptr;
    }
    void setFirstChildRenderingLayer(const void *, std::int32_t) override {}
    void setColor(const void *, std::uint32_t, std::uint32_t) override {}
    void setMaterialFlag(const void *, std::uint32_t, bool) override {}
    void registerShadow(const void *) override {}
    const void *findMesh() override { return &mesh; }
};
std::vector<CityAnimationClip> clips() {
    std::vector<CityAnimationClip> result;
    for (std::uint32_t i = 0; i < 213; ++i) {
        CityAnimationClip clip{"clip" + std::to_string(i), 101, {}};
        clip.source = CityAnimationSource{i, std::int32_t(i * 1000), std::int32_t(i * 1000 + 101)};
        clip.channels.push_back({{}, CityAnimationTransform::translation, {{0, {0, 0, 0, 0}}, {101, {1, 0, 0, 0}}}, "Bip01-node"});
        result.push_back(std::move(clip));
    }
    return result;
}

struct World;

// Every unported callee, in the projected form of the original endpoints.
struct PlayerHost final : RetailPlayerObjectHost {
    World &w;
    Lines &lines;
    explicit PlayerHost(World &world, Lines &l) : w(world), lines(l) {}
    void log(const std::string &s) { lines.push_back(s); }
    std::int32_t frameTime = 1000, frameEnded = 0, frameCinematic = 0, combatSwitch = 0;
    bool immobilized = false;
    static std::string name(const std::optional<std::string> &v) { return v ? *v : "null"; }
    std::vector<std::int32_t> random;

    // ---- RetailPlayerObjectHost
    std::int32_t realTime() override {
        log("realTime");
        return frameTime;
    }
    void processWantedLevel() override { log("WantedLevelManager::_processWantedLevel(unknown8=0)"); }
    void controlsUpdate() override { log("CControlManager::update"); }
    bool hudIsNearShop() override {
        log("CHudManager::isNearShop");
        return false;
    }
    void hudNearShop() override { notReached("nearShop"); }
    void hudNotNearShop() override { log("CHudManager::notNearShop"); }
    RetailActorHeadingPoint cameraPosition() override {
        log("CameraManager::getPosition");
        return {10.f, -480.f, 150.f};
    }
    bool updateAnimation(float elapsed) override {
        log("Character::updateAnimation(" + fb(elapsed) + ")");
        return frameEnded != 0;
    }
    RetailActorHeadingPoint rootBonePosition() override { return {1.5f, -2.5f, 90.f}; }
    void raiseNpcVehicleEvent(std::int32_t, const std::optional<std::string> &) override { notReached("EvNPCVehicle"); }
    bool vehicleIsDead(const std::string &) override { notReached("vehicle isDead"); }
    bool moveTo(const std::string &) override { notReached("moveTo"); }
    void onObjectKilled(RetailLevelObject *) override { notReached("onObjectKilled"); }
    // _SetTarget's callees (OG-170): the CameraManager (mode +0x10 = 0, the ctor's store), the
    // Lock, NPC::notifyTargeted and Character::goToCombatIdle.
    struct TargetWorld final : RetailPlayerTargetHost, RetailPlayerTargetCamera, RetailPlayerTargetLock {
        PlayerHost &h;
        std::int32_t cameraMode = 0;
        explicit TargetWorld(PlayerHost &host) : h(host) {}
        void notifyNpcTargeted(RetailTargetEntity &, bool targeted, RetailTargetEntity &) override {
            h.log("NPC::notifyTargeted(" + std::to_string(targeted) + ")");
        }
        RetailPlayerTargetCamera &camera() override {
            h.log("CameraManager::getInstance");
            return *this;
        }
        void combatIdle(RetailTargetEntity &) override { h.log("Character::goToCombatIdle"); }
        RetailPlayerTargetLock &lock() override {
            h.log("Lock::getInstance");
            return *this;
        }
        std::int32_t mode() override { return cameraMode; }
        void enterMode(std::int32_t mode, RetailTargetEntity &, float transition, bool flag) override {
            h.log("CameraManager::enterMode(" + std::to_string(mode) + "," + fb(transition) + "," + std::to_string(flag) +
                  ")");
        }
        void setTarget(const std::shared_ptr<RetailTargetEntity> &t) override {
            h.log(std::string("Lock::setTarget(") + (t ? "object" : "null") + ")");
        }
    } targets{*this};
    RetailPlayerTargetHost &targetWorld() override { return targets; }
    bool orientTowards(const RetailActorHeadingPoint &) override { notReached("orientTowards"); }
    void vehicleStop(const std::string &) override { notReached("Vehicle::Stop"); }
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(const std::string &) override { notReached("vehicleObject"); }
    std::optional<std::string> vehicleName(const RetailCharacterVehicle *) override { notReached("vehicleName"); }
    void ready(float) override { notReached("Character::ready"); }
    void exitSniping(bool on) override { log("CControlManager::exitSniping(" + std::to_string(on) + ")"); }
    void vehicleApplyDamage(const std::string &, std::int32_t, RetailLevelObject *, bool) override { notReached("vehicle damage"); }
    void recordDamage(std::int32_t) override { notReached("recordDamage"); }
    void retypeUsedVehicle(const std::string &) override {
        log("Vehicle::getSpawnType");
        log("GameObjectManager::RemoveGameObjectOfType(3)"); // the configured spawn type
        log("GameObjectManager::AddGameObjectOfType(11)");
        log("Vehicle::setSpawnType(11)");
    }
    void releaseRentedVehicle(const std::string &) override {} // flags344 bit 0x10000 clear: no rent
    std::unique_ptr<RetailCharacterPhysics> createPhysicAttributes(RetailPhysicsOwnerState &owner) override;
    void freezeRunningScripts(std::int32_t context) override {
        log("ScriptManager::freezeRunningScripts(" + std::to_string(context) + ")");
    }
    void unlockFrozenScripts() override { log("ScriptManager::unlockFrozenScripts"); }
    void resetWantedLevel() override { log("WantedLevelManager::resetWantedLevel"); }
    std::shared_ptr<RetailActorScene> constructContextScene(const char *filename) override;
    RetailPlayerContextAnimation bindContextAnimation(RetailActorScene &, const char *bone) override;
    void setContextMaterialFiltering(RetailActorScene &, bool bilinear, bool trilinear) override {
        log("GS3DStuff::SetMaterialFiltering(" + std::to_string(bilinear) + "," + std::to_string(trilinear) + ")");
    }
    void setContextCulling(RetailActorScene &, std::int32_t type) override {
        log("GS3DStuff::SetCulling(" + std::to_string(type) + ")");
    }
    void bindBodyUserData(RetailActorScene &) override { log("Box2DUserInfo(FindAMesh)"); }
    void hudSwitchWeapon(std::int32_t id) override { log("CHudManager::switchWeapon(" + std::to_string(id) + ")"); }
    void hudShowCash(bool show) override { log("CHudManager::showCash(" + std::to_string(show) + ")"); }
    void updateContextSky(bool jail) override { log("GS3DStuff::sky(" + std::to_string(jail) + ")"); }
    void setMap(std::int32_t type) override { log("Map::setMap(" + std::to_string(type) + ")"); }
    void retroEffect(bool on) override { log("CHudManager::retroEffect(" + std::to_string(on) + ")"); }
    void sampleAndSave() override { log("SaveGame::SampleAndSave"); }
    bool switchCombatAnimation() override {
        log("Character::switchCombatAnimation");
        return combatSwitch != 0;
    }
    // ---- RetailPlayerHost (the car interaction): not reached by the on-foot families.
    RetailPlayerVehicleFields vehicleFields(const std::string &) override {
        RetailPlayerVehicleFields v;
        v.immobilized = immobilized;
        return v;
    }
    bool isInCinematic() override {
        log("ScriptManager::isInCinematic");
        return frameCinematic != 0;
    }
    bool areBlockingCommandsSkipped() override {
        log("ScriptManager::areBlockingCommandsSkipped");
        return false;
    }
    void playerDrives(const std::optional<std::string> &v) override { log("ScriptManager::playerDrives(" + name(v) + ")"); }
    void lockControls() override { notReached("lock"); }
    void unlockControls() override { log("CControlManager::unlock()"); }
    void enterCar(bool camera) override;
    void exitCar(bool camera) override { log("CControlManager::exitCar(" + std::to_string(camera) + ")"); }
    void switchHudWeapon() override { log("CHudManager::switchWeapon()"); }
    void cameraFollowPlayer() override { notReached("camera"); }
    void cameraGoBehind(const std::optional<std::string> &) override { notReached("camera"); }
    void cameraGoToSide(bool) override { notReached("camera"); }
    void setTouchScreenInputs(bool on) override { log("CameraManager::setTouchScreenInputs(" + std::to_string(on) + ")"); }
    void raisePlayerEvent(std::int32_t id) override { log("EventManager::raise(type=22,id=" + std::to_string(id) + ")"); }
    void playSound(std::int32_t sound, bool loop) override {
        log("SoundManager::playEx(" + std::to_string(sound) + ",1," + std::to_string(loop) + ")");
    }
    void stopSound(std::int32_t id) override { log("SoundManager::stop(" + std::to_string(id) + ",-1,0)"); }
    void setDoorVehicle(const std::string &) override { notReached("s_vehicle"); }
    bool isCurrentAnimation(std::int32_t) override { notReached("isCurrentAnimation (self)"); }
    std::int32_t specificAnimation(std::int32_t) override { notReached("specific (self)"); }
    void setAnimation(const std::optional<std::string> &, std::int32_t, float, bool, bool, bool) override {
        notReached("driver setAnimation");
    }
    void setAnim(std::int32_t, bool, bool, bool, float) override { notReached("setAnim (self)"); }
    void removeCollisions() override { notReached("self"); }
    void resetCollisions() override { notReached("self"); }
    void positionInVehicle(bool) override { notReached("positionInVehicle"); }
    void moveToDoor(const std::string &, RetailPlayerDoor) override { notReached("moveToDoor"); }
    void syncBodyToPosition() override { notReached("sync"); }
    void faceAwayFromVehicleRight(const std::string &) override { notReached("face"); }
    void alignRotationToSceneUp() override { notReached("align"); }
    void rotateSceneToVehicle(const std::string &) override { notReached("rotate"); }
    void copyVehiclePhysicInfo(const std::string &) override { notReached("physic info"); }
    void setTarget(bool) override { notReached("_SetTarget(0, camera) (answered by the Player)"); }
    std::int32_t ambientSound() override { notReached("self"); }
    void showWeapon(bool) override { notReached("self"); }
    bool weaponUsableFromVehicle() override { notReached("self"); }
    void hideMesh() override { notReached("self"); }
    void showMesh() override { notReached("self"); }
    void justStoleCar(const std::optional<std::string> &) override { notReached("justStoleCar"); }
    void setVehicle(const std::optional<std::string> &) override { notReached("self"); }
    std::uint32_t lrand48() override {
        log("lrand48");
        require(!random.empty(), "lrand48 without a configured value");
        const auto v = random.front();
        random.erase(random.begin());
        return static_cast<std::uint32_t>(v);
    }
    std::int32_t metatype(const std::string &) override { notReached("metatype"); }
    void immobilize(const std::string &) override { notReached("immobilize"); }
    void mobilize(const std::string &v) override { log("Vehicle::mobilize(" + v + ")"); }
    void openDoor(const std::string &, bool) override { notReached("door"); }
    void openDoorFromInside(const std::string &, bool) override { notReached("door"); }
    void closeDoor(const std::string &, bool) override { notReached("door"); }
    RetailPlayerDoor nearestDoor(const std::string &) override { notReached("door"); }
    void setDriverToPlayer(const std::string &v) override { log("Vehicle::setDriver(" + v + ")"); }
    void vehicleStartDriving(const std::string &v) override { log("Vehicle::startDriving(" + v + ")"); }
    void vehicleStopDriving(const std::string &) override { notReached("drive"); }
    float vehicleSpeed(const std::string &) override { notReached("speed"); }
    // OG-179: the teleportTo self calls the Player answers itself.
    void storeFacingFromFront() override { notReached("self"); }
    void setCameraOffset(const std::array<float, 3> &) override { notReached("self"); }
    void setSceneRotation(const std::array<float, 4> &) override { notReached("self"); }
    void setPosition(const std::array<float, 3> &) override { notReached("self"); }
    std::array<float, 3> position() override { notReached("self"); }
    // OG-179: the teleportTo callees the Player forwards.
    void clearDoorVehicle() override { log("GS3DStuff::s_vehicle=0"); }
    void hudWalking() override { log("CHudManager::walking"); }
    void initPhysicAttributes(std::uint16_t material, std::uint16_t triangle,
                              const std::array<float, 3> &position) override {
        log("PhysicAttributes::Init(" + std::to_string(material) + "," + std::to_string(triangle) + "," +
            vecs(position) + ")");
    }
};

struct Observer final : RetailPlayerObserver {
    Lines &lines;
    explicit Observer(Lines &l) : lines(l) {}
    void call(std::string_view callee) override { lines.emplace_back(callee); }
};

// Virtual-slot endpoints of the oracle (die, Stop): recorded, not executed.
class TestPlayer final : public RetailPlayerObject {
  public:
    Lines &lines;
    TestPlayer(RetailPlayerWorld &w, b2World &b, Lines &l) : RetailPlayerObject(w, b), lines(l) {}
    void die(bool animate) override { lines.push_back("Character::die(" + std::to_string(animate) + ")"); }
    void stop() override { lines.push_back("PlayerTest::Stop"); }
};

struct World {
    Lines lines;
    RetailActorGraph graph;
    Timer timer;
    RetailScenePoolManager pools{graph, timer};
    RetailLevelObjectTables tables;
    CityMetatypeCatalog metatypes = catalogue();
    Factory factory;
    LevelHosts hosts;
    Terrain terrainData;
    RetailHeightTerrain terrain{terrainData.mesh, terrainData.nav};
    b2World physicsWorld{worldBounds(), b2Vec2(0, 0), true};
    RetailCharacterGlobals globals;
    CharHost charHost;
    Random random;
    std::int32_t playerContext = -1;
    RetailWeaponAmmo ammo{playerContext};
    ReloadSound reloadSound;
    Lifetime lifetime;
    RetailGameObjectManagerLists gom{lifetime};
    RetailLevelObjectWorld level{tables, metatypes, gom, pools, graph, hosts, hosts};
    RetailCharacterWorld character{level, globals, charHost, random, ammo, reloadSound};
    RetailPlayerGlobals playerGlobals;
    PlayerHost host{*this, lines};
    WeaponHost weaponHost;
    WeaponObjects weaponObjects{weaponHost};
    ManagerHost managerHost;
    RetailWeaponManager weapons{ammo, weaponObjects, weaponHost, managerHost};
    RetailPhysicsOwnerState owner{5, 0, 0, 0};
    RetailFactions factions;
    RetailPlayerWorld playerWorld{character, playerGlobals, host, weapons, playerContext, owner, factions};
    RetailActorAnimationCatalog catalog{clips()};
    std::vector<std::shared_ptr<RetailActorScene>> shadowScenes;
    std::vector<std::unique_ptr<AnimationScene>> animationScenes;
    std::vector<std::unique_ptr<RetailActorAnimationBinding>> bindings;
    RetailPlayerObject *player = nullptr;
    World() { tables.setup(); }
};

std::unique_ptr<RetailCharacterPhysics> PlayerHost::createPhysicAttributes(RetailPhysicsOwnerState &owner) {
    log("new PhysicAttributes(1,0)");
    return std::make_unique<TestPhysics>(w.terrain, w.physicsWorld, owner);
}
// CControlManager::enterCar: recorded, then its PlayerTest::startDriving.
void PlayerHost::enterCar(bool camera) {
    log("CControlManager::enterCar(" + std::to_string(camera) + ")");
    w.player->startDriving();
}
std::shared_ptr<RetailActorScene> PlayerHost::constructContextScene(const char *filename) {
    log(std::string("constructScene(") + (filename ? filename : "null") + ")");
    return w.factory.constructScene(filename ? filename : "");
}
RetailPlayerContextAnimation PlayerHost::bindContextAnimation(RetailActorScene &, const char *bone) {
    log(std::string("Character::bindAnimation(") + bone + ")");
    auto shadow = std::make_shared<RetailActorScene>(w.factory.source);
    w.graph.attachActor(shadow);
    w.shadowScenes.push_back(shadow);
    w.animationScenes.push_back(std::make_unique<AnimationScene>(shadow->root()));
    auto &m = w.player->movementState();
    w.bindings.push_back(std::make_unique<RetailActorAnimationBinding>(w.catalog, *w.animationScenes.back(),
                                                                       m.animation, m.movementFlags));
    return {w.bindings.back().get(), &shadow->root()};
}

std::uint64_t fnv(const Lines &lines) {
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (const auto &line : lines) {
        for (unsigned char c : line) {
            h ^= c;
            h *= 0x100000001b3ull;
        }
        h ^= '\n';
        h *= 0x100000001b3ull;
    }
    return h;
}

std::string state(World &w, TestPlayer &p) {
    auto &m = p.movementState();
    auto &a = m.animation;
    auto &root = p.sceneNode()->root();
    const auto *body = p.characterPhysics()->actor().body();
    std::string rot, abs;
    for (int i = 0; i < 4; ++i)
        rot += (i ? "," : "") + fb(root.rotation()[std::size_t(i)]);
    for (int i = 0; i < 16; ++i)
        abs += (i ? "," : "") + fb(root.absolute()[std::size_t(i)]);
    const auto length = a.endMs - a.startMs;
    std::ostringstream s;
    s << "state flags240=" << hx(m.movementFlags) << " anim=" << a.animation << " start=" << a.startMs
      << " end=" << a.endMs << " len=" << length << " cursor=" << fb(a.cursor) << " rate=" << fb(a.rate)
      << " opts=" << int(a.loop) << int(a.rootMotion) << int(a.directionalMotion) << " next=" << a.nextAnimation
      << " u308=" << fb(p.unknown308) << " u332=" << p.unknown332 << " u336=" << fb(p.unknown336)
      << " u357=" << int(p.unknown357) << " u388=" << std::int32_t(p.unknown388) << " speed=" << fb(p.speed)
      << " facing=" << vecs(p.facing) << " camera=" << vecs(p.cameraOffset) << " root68=" << fb(p.root68) << ","
      << fb(p.root72) << " adjusted=" << vecs(m.adjustedDestinationCm) << " reachable=" << int(m.destinationReachable)
      << " health=" << p.healthField() << " shadowBase=" << fb(p.floor.heightCm) << " car372=" << p.carState().carState
      << " visible376=" << int(p.carState().vehicleVisibleInCinematic) << " unknown260=" << int(p.exitPendingFlag())
      << " vel=" << fb(body->GetLinearVelocity().x) << "," << fb(body->GetLinearVelocity().y)
      << " ang=" << fb(body->GetAngularVelocity()) << " rot=" << rot << " pos=" << vecs(root.position())
      << " abs=" << abs << " vis=" << int(root.locallyVisible()) << int(p.shadowNode()->locallyVisible());
    std::string shadowRot;
    for (int i = 0; i < 4; ++i)
        shadowRot += (i ? "," : "") + fb(p.shadowNode()->rotation()[std::size_t(i)]);
    s << " shadow=" << shadowRot << "/" << vecs(p.shadowNode()->position());
    (void)w;
    return s.str();
}

Lines replay(const OriginalPlayerCase &oc) {
    World w;
    w.weapons.init();

    auto player = std::make_shared<TestPlayer>(w.playerWorld, w.physicsWorld, w.lines);
    w.player = player.get();
    w.charHost.playerCharacter = player.get();
    Observer observer(w.lines);
    // The constructor and switchContext(Context0, false), as at world-load step 9.
    player->switchContext(0, false);
    require(w.playerContext == 0, "switchContext stores the context word the ammo store borrows");
    w.lines.clear();
    player->setObserver(&observer);
    const auto &q = oc.params;
    // Configured state (the oracle's same words).
    auto &m = player->movementState();
    m.movementFlags = std::uint32_t(q[pFlags240]);
    auto &a = m.animation;
    a.animation = q[pAnim];
    a.startMs = q[pAnim] * 1000;
    a.endMs = q[pAnim] * 1000 + 101;
    a.cursor = real(q[pCursor]);
    a.rate = 1.f;
    a.loop = a.rootMotion = a.directionalMotion = false;
    a.nextAnimation = -1;
    a.speedMultiplier = q[pMul];
    a.rootHeight = 0.f;
    player->setAnimationContext(q[pContext212]);
    player->setHealth(q[pHealth]);
    player->setExitPending(q[pUnknown260] != 0);
    player->unknown308 = real(q[pU308]);
    player->unknown336 = real(q[pU336]);
    player->unknown332 = q[pU332];
    player->unknown388 = std::uint32_t(q[pU388]);
    player->facing = {0.f, 1.f, 0.f};
    player->cameraOffset = {0.f, 1.f, 0.f};
    m.destinationCm = {0.f, 0.f, 0.f};
    m.adjustedDestinationCm = {0.f, 0.f, 0.f};
    m.destinationReachable = false;
    w.host.combatSwitch = q[pCombatSwitch];
    w.host.immobilized = q[pImmobilized] != 0;
    player->carState().carState = q[pCar372];
    if (q[pVehicle])
        player->carState().vehicle = "car";
    if (q[pNear312])
        player->scriptState().nearVehicle = "car";
    w.host.random = oc.rand;
    // The PhysicAttributes height slot 0 on the fixture triangle (buffer 0, height 10 cm).
    player->characterPhysics()->actor().heightController().initializeSelected(0, {0, 0}, {10.f, 20.f, 0.f});
    // Materials: the native slot 0 buffer is 0 (initialized triangle 0); the constants equal it when
    // the original constant equals the configured PhysicInfo buffer.
    const auto selected = std::int32_t(player->characterPhysics()->selectedBuffer());
    static RetailPhysicMaterialTypes materialTypes;
    materialTypes = RetailPhysicMaterialTypes{};
    materialTypes.value[6] = q[pWater] == q[pMaterial] ? selected : selected + 6;
    materialTypes.value[5] = 5 == q[pMaterial] ? selected : selected + 5;
    materialTypes.value[7] = 7 == q[pMaterial] ? selected : selected + 7;
    w.playerGlobals.materialTypes = w.globals.materialTypes = &materialTypes;
    // The current weapon (index 0 of context 0).
    auto *weapon = w.weapons.getCurrentWeapon();
    CityWeaponMetatype record{"weapon", 0, q[pClip], 0, 0, 0, "", (q[pWeaponFlags] & 1) != 0,
                              (q[pWeaponFlags] & 4) != 0, 0, 0, q[pWeaponType]};
    weapon->loadScalars(record);
    // Scene: position (10, 20, 0), identity rotation, absolute refreshed; body angular velocity.
    auto &root = player->sceneNode()->root();
    root.setPosition({10.f, 20.f, 0.f});
    root.setRotation({0.f, 0.f, 0.f, 1.f});
    root.updateAbsolutePosition(false);
    player->characterPhysics()->actor().body()->SetAngularVelocity(0.25f);
    Lines out;
    for (std::size_t i = 0; i < oc.frames.size(); ++i) {
        const auto &f = oc.frames[i];
        w.host.frameTime = f.time;
        w.host.frameEnded = f.ended;
        w.host.frameCinematic = f.cinematic;
        for (std::size_t k = 0; k < 4; ++k)
            player->movementKeys[k] = (f.keys >> k) & 1;
        w.lines.clear();
        if (f.pre)
            player->stopMoving(f.pre == 2);
        player->update();
        if (f.scene)
            player->updateSceneNode();
        out.push_back("frame " + std::to_string(i));
        out.insert(out.end(), w.lines.begin(), w.lines.end());
        out.push_back(state(w, *player));
    }
    return out;
}
// Native-only (source order, PlayerTest.cpp:2033-2101 and 2106-2202): the constructor's host
// calls and words, switchContext's first-time and kept-scene paths and its save rule, applyDamage's
// armor.
void nativeChecks() {
    World w;
    w.weapons.init();
    auto player = std::make_shared<TestPlayer>(w.playerWorld, w.physicsWorld, w.lines);
    w.player = player.get();
    w.charHost.playerCharacter = player.get();
    // _SetTarget(0, false) (OG-170: native): CameraManager mode 0 and changeCamera false, so no
    // enterMode; Lock::setTarget(NULL). Factions::init is native (no host call).
    require((w.lines == Lines{"new PhysicAttributes(1,0)", "CameraManager::getInstance", "Lock::getInstance",
                              "Lock::setTarget(null)", "realTime"}),
            "ctor host calls");
    require((w.factions.relations() == std::array<std::int32_t, 6>{0, 1, 2, 0, 0, 0}), "ctor Factions::init");
    require(!player->lockRequested && !player->targetLocked && !player->lockUpdatePending &&
                !player->target().entity(),
            "ctor _SetTarget(0, false) words");
    require(player->cachedMetatype() == 254 && w.tables.category[254] == 8 && player->flags() == 3 &&
                player->healthField() == 300 && player->maxHealthField() == 300 &&
                player->currentAnimationId() == 999999 && (player->flags240() & 0xff) == 1 &&
                player->weaponState().cash == 10000 && w.playerContext == -1 && player->unknown388 == 1000,
            "ctor words");
    auto *body = player->characterPhysics()->actor().body();
    require(body->GetMass() == 0.01f && body->GetShapeList()->GetFilterData().categoryBits == 2 &&
                body->GetShapeList()->GetFilterData().maskBits == 0xffff,
            "ctor body");
    const Lines first{"ScriptManager::freezeRunningScripts(-1)", "ScriptManager::unlockFrozenScripts",
                      "WantedLevelManager::resetWantedLevel", "constructScene(./char_pthug.bdae)",
                      "Character::bindAnimation(Bip01-node)", "GS3DStuff::SetMaterialFiltering(0,1)",
                      "GS3DStuff::SetCulling(2)",
                      "Box2DUserInfo(FindAMesh)", "CHudManager::switchWeapon(0)", "CHudManager::showCash(1)",
                      "GS3DStuff::sky(0)", "Map::setMap(0)", "CHudManager::retroEffect(0)"};
    w.lines.clear();
    player->switchContext(0, false);
    require(w.lines == first && w.playerContext == 0 && player->currentAnimationId() == 165, "switchContext(0) first");
    auto *normal = player->sceneNode();
    // The native part of the new scene's preparation (OG-170): SetMaterialFlag 16/2/4 and the four
    // SetColor calls on the scene's one mesh material; CleanNode leaves the scene (no "_PIVOT").
    {
        const auto &material = normal->materialLibrary().at(0)->state();
        RetailMaterialState expected;
        expected.setFlag(16, true);
        expected.setFlag(2, true);
        expected.setFlag(4, true);
        expected.setColor(0xff3f3f3fu, 3);
        expected.setColor(0xffffffffu, 0);
        expected.setColor(0xffffffffu, 1);
        expected.setColor(0xffe5e5e5u, 2);
        require(material.flags == expected.flags && material.vertexColorControl == expected.vertexColorControl &&
                    material.emissive == 0xff3f3f3fu && material.diffuse == 0xffffffffu &&
                    material.ambient == 0xffffffffu && material.specular == 0xffe5e5e5u &&
                    material.dirtyFlags == expected.dirtyFlags,
                "switchContext scene materials");
        require(normal->root().parent() == &w.graph.root(), "switchContext scene root addChild after CleanNode");
    }
    w.lines.clear();
    player->switchContext(0, true);
    require(w.lines.empty(), "switchContext to the current context returns at once");
    player->switchContext(1, true);
    require(w.lines.back() == "SaveGame::SampleAndSave" && w.lines[3] == "constructScene(./char_pthug_jail.bdae)" &&
                player->sceneNode() != normal && w.playerContext == 1,
            "switchContext(1) first, with the save");
    w.lines.clear();
    player->switchContext(0, true);
    require(player->sceneNode() == normal &&
                std::find(w.lines.begin(), w.lines.end(), "constructScene(./char_pthug.bdae)") == w.lines.end() &&
                w.lines.back() == "SaveGame::SampleAndSave",
            "switchContext back to a kept context scene");
    player->contextArmor[0] = 30;
    player->setHealth(300);
    player->applyDamage(50, nullptr, false);
    require(player->contextArmor[0] == -20 && player->healthField() == 280, "applyDamage armor first");
    player->applyDamage(10, nullptr, true);
    require(player->healthField() == 270, "applyDamage bypassing armor");
}

// OG-170: Factions (0x2fbf79..0x2fc02d), PlayerTest::_SetTarget 0x301261 with a replacement and
// back to NULL, and GS3DStuff::CleanNode 0x2dc2cd.
struct TargetObject final : RetailLevelObject {
    std::int32_t category;
    TargetObject(RetailLevelObjectWorld &w, std::int32_t c) : RetailLevelObject(w), category(c) {}
    std::int32_t levelCategory() override { return category; }
};
std::shared_ptr<const RetailActorSceneSource> pivotSource(bool pivotLeaf) {
    auto result = std::make_shared<RetailActorSceneSource>();
    auto &m = result->model;
    m.path = "pivot.bdae";
    const auto node = [](const char *uid, const char *display, std::int32_t parent) {
        CityNode n{};
        n.name = uid;
        n.displayName = display;
        n.parent = parent;
        n.rotation = {0, 0, 0, 1};
        n.scale = {1, 1, 1};
        return n;
    };
    m.nodes.push_back(node("a", "door_PIVOT", -1)); // a pivot with a child: kept
    m.nodes.push_back(node("b", "door", 0));
    m.nodes.push_back(node("c", pivotLeaf ? "x_PIVOT_y" : "x_pivot", -1)); // strstr is case-sensitive
    m.visualScenes.push_back({"visual", "visual", 0, 3});
    return result;
}
// OG-179: PlayerTest::teleportTo 0x304895 on foot over this Player (the call sequence is the
// RetailPlayer original cases, tests/retail_player.cpp): ResetPlayerTest's facing and camera offset,
// the scene rotation, SetPosition and the forwarded callees.
void og179Checks() {
    World w;
    w.weapons.init();
    auto player = std::make_shared<TestPlayer>(w.playerWorld, w.physicsWorld, w.lines);
    w.player = player.get();
    w.charHost.playerCharacter = player.get();
    player->switchContext(0, false);
    auto &root = player->sceneNode()->root();
    root.setPosition({10.f, 20.f, 0.f});
    root.setRotation({0.f, 0.f, 0.70710677f, 0.70710677f});
    root.updateAbsolutePosition(false);
    const auto front = player->getFront();
    player->carState().carState = RetailPlayerCarState::entering;
    w.lines.clear();
    const RetailPlayerTeleportTarget target{{0.f, 0.f, 1.f, 0.f}, {120.f, -40.f, 5.f}, 3, 9};
    player->teleportTo(target);
    require(player->carState().carState == 0, "teleportTo stores +372 = 0");
    require((player->facing == std::array<float, 3>{front[0], front[1], front[2]}),
            "ResetPlayerTest stores facing = GetFront() (before the new rotation)");
    require((player->cameraOffset == std::array<float, 3>{0.f, 1.f, 0.f}), "ResetPlayerTest camera offset");
    require((root.rotation() == RetailSceneQuaternion{0.f, 0.f, 1.f, 0.f}), "sceneNode->setRotation(GetRotation())");
    const auto at = player->getPosition();
    require(at[0] == 120.f && at[1] == -40.f && at[2] == 5.f, "Character::SetPosition(GetPosition())");
    const auto has = [&](const std::string &line) {
        return std::find(w.lines.begin(), w.lines.end(), line) != w.lines.end();
    };
    require(has("GS3DStuff::s_vehicle=0") && has("CHudManager::walking") &&
                has("PhysicAttributes::Init(3,9," + vecs(std::array<float, 3>{at[0], at[1], at[2]}) + ")"),
            "teleportTo forwarded callees");
}

void og170Checks() {
    // ---- Factions
    RetailFactions factions;
    require((factions.relations() == std::array<std::int32_t, 6>{}), "Factions::s_factions is .bss zero");
    factions.setFactionAsEnemy(4);
    factions.init();
    require((factions.relations() == std::array<std::int32_t, 6>{0, 1, 2, 0, 0, 0}), "Factions::init");
    factions.setFactionAsEnemy(1);
    factions.setFactionAsFriendly(5);
    factions.setFactionAsNeutral(2);
    require(factions.isFactionEnemy(1) && !factions.isFactionFriendly(1) && factions.isFactionFriendly(5) &&
                factions.isFactionNeutral(2) && !factions.isFactionEnemy(2),
            "Factions setters / predicates");
    bool threw = false;
    try {
        (void)factions.isFactionNeutral(6);
    } catch (const std::out_of_range &) {
        threw = true;
    }
    require(threw, "Factions index outside 0..5");

    // ---- _SetTarget
    World w;
    w.weapons.init();
    auto player = std::make_shared<TestPlayer>(w.playerWorld, w.physicsWorld, w.lines);
    w.player = player.get();
    w.charHost.playerCharacter = player.get();
    auto npc = std::make_shared<TargetObject>(w.level, 5);
    auto car = std::make_shared<TargetObject>(w.level, 3);
    player->lockRequested = true;
    player->lockUpdatePending = true;
    w.lines.clear();
    player->setPlayerTarget(npc, true);
    require((w.lines == Lines{"NPC::notifyTargeted(1)", "CameraManager::getInstance",
                              "CameraManager::enterMode(1,3e99999a,0)", "Character::goToCombatIdle",
                              "Lock::getInstance", "Lock::setTarget(object)"}),
            "_SetTarget(npc, true) calls");
    require(player->target().entity() == npc && player->targetLocked && !player->lockUpdatePending &&
                player->lockRequested,
            "_SetTarget(npc, true) words");
    w.lines.clear();
    player->setPlayerTarget(car, false); // the previous NPC is released; no camera change
    require((w.lines == Lines{"NPC::notifyTargeted(0)", "Character::goToCombatIdle", "Lock::getInstance",
                              "Lock::setTarget(object)"}),
            "_SetTarget(car, false) calls");
    w.lines.clear();
    player->setPlayerTarget(nullptr, true); // flags240 & 0xfe == 0: enterMode(0)
    require((w.lines == Lines{"CameraManager::getInstance", "CameraManager::getInstance",
                              "CameraManager::enterMode(0,3e99999a,0)", "Lock::getInstance", "Lock::setTarget(null)"}),
            "_SetTarget(0, true) calls");
    require(!player->target().entity() && !player->targetLocked && !player->lockRequested, "_SetTarget(0, true) words");
    w.lines.clear();
    player->movementState().movementFlags |= 0x2u; // a movement mode other than 0/1
    player->setPlayerTarget(nullptr, true);
    require((w.lines == Lines{"CameraManager::getInstance", "Lock::getInstance", "Lock::setTarget(null)"}),
            "_SetTarget(0, true) while moving");
    w.lines.clear();
    w.host.targets.cameraMode = 1; // the lock camera returns to the follow camera
    player->setPlayerTarget(nullptr, false);
    require((w.lines == Lines{"CameraManager::getInstance", "CameraManager::getInstance",
                              "CameraManager::enterMode(0,3e99999a,0)", "Lock::getInstance", "Lock::setTarget(null)"}),
            "_SetTarget(0, false) in lock mode");

    // ---- CleanNode
    retailCleanNode(static_cast<RetailActorScene *>(nullptr)); // CleanNode(NULL) returns
    auto kept = std::make_shared<RetailActorScene>(pivotSource(false));
    auto &visual = *kept->root().children().at(0);
    const auto before = visual.children();
    retailCleanNode(kept.get());
    require(visual.children() == before && before.size() == 2 && before[0]->children().size() == 1,
            "CleanNode keeps a \"_PIVOT\" node with a child and non-pivot leaves");
    auto leaf = std::make_shared<RetailActorScene>(pivotSource(true));
    threw = false;
    try {
        retailCleanNode(leaf.get());
    } catch (const std::logic_error &) {
        threw = true;
    }
    require(threw, "CleanNode removal inside an actor scene has no native owner");
}
} // namespace

int main(int argc, char **argv) {
    std::string dump;
    for (int i = 1; i + 1 < argc; ++i)
        if (std::string(argv[i]) == "--dump")
            dump = argv[i + 1];
    int failures = 0;
    try {
        nativeChecks();
    } catch (const std::exception &e) {
        std::cerr << "native check: " << e.what() << '\n';
        ++failures;
    }
    try {
        og170Checks();
    } catch (const std::exception &e) {
        std::cerr << "OG-170 check: " << e.what() << '\n';
        ++failures;
    }
    try {
        og179Checks();
    } catch (const std::exception &e) {
        std::cerr << "OG-179 check: " << e.what() << '\n';
        ++failures;
    }
    std::size_t index = 0, lineTotal = 0;
    std::ofstream file;
    if (!dump.empty())
        file.open(dump);
    for (const auto &oc : originalPlayerCases()) {
        try {
            const auto lines = replay(oc);
            if (file)
                for (const auto &l : lines)
                    file << index << ": " << l << '\n';
            lineTotal += lines.size();
            if (lines.size() != oc.lines || fnv(lines) != oc.digest) {
                ++failures;
                std::cerr << "case " << index << " differs: " << lines.size() << " lines (original " << oc.lines << ")\n";
            }
        } catch (const std::exception &e) {
            ++failures;
            std::cerr << "case " << index << " threw: " << e.what() << '\n';
        }
        ++index;
    }
    if (failures) {
        std::cerr << failures << " of " << index << " original Player cases differ\n";
        return 1;
    }
    std::cout << "retail_player_object: " << index << " original multi-frame cases, " << lineTotal
              << " projected lines matched\n";
    return 0;
}
