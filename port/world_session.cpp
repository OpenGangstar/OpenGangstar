#include "world_session.h"

#include "retail_actor_deformation.h"
#include "retail_actor_resource.h"
#include "retail_collada_animator.h"
#include "retail_level_object_kinds.h"
#include "retail_vehicle.h"
#include "retail_weapon_manager.h"
#include "world_host_npc.h"
#include "world_host_side_mission_session.h"

#include "menu_runtime_fx.h"

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
// The original passes "./<name>"; the native asset readers open "<name>" (as retail_session.cpp).
std::string withoutDot(const std::string &path) { return path.rfind("./", 0) == 0 ? path.substr(2) : path; }
std::string withoutDot(const char *path) {
    if (!path)
        throw std::invalid_argument("NULL resource path.");
    return withoutDot(std::string(path));
}

} // namespace

// ---------------------------------------------------------------- device clock
std::uint32_t RetailDeviceTimer::getRealTime() {
    if (source)
        return source->getRealTime();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - epoch);
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(elapsed.count()));
}

// ---------------------------------------------------------------- video driver options
void RetailVideoDriverOptions::setNullDriverOption(std::uint32_t option, bool value) {
    // CNullDriver::setOption 0x2bf775.
    if (value) {
        if (option & 0xfu)
            word &= ~0xfu; // 0x2bf798: bics options, #0xf
        word |= option;
    } else {
        word &= ~option;
    }
}

void RetailVideoDriverOptions::setOption(std::uint32_t option, bool value) {
    setNullDriverOption(option, value);
    // CCommonGLDriver::setOption 0x2c5a51: `if ((option & 0x80) && !value)` vt+0x1d8, then
    // `if (+0x544) options |= 0x80`.
    if ((option & 0x80u) && !value)
        throw std::logic_error("CCommonGLDriver::setOption(0x80, false) 0x2c5a6c: the driver's vt+0x1d8 call and "
                               "its +0x544 test are GL renderer state with no native owner.");
}

// ---------------------------------------------------------------- CGameFactory / CCarFactory
RetailColladaSceneFactory::RetailColladaSceneFactory(FileSystemBase &resources,
                                                     RetailColladaAnimatorDatabase &animatorDatabase, Kind kind,
                                                     RetailVehicleSceneBindings *carBindings)
    : files(resources), animators(animatorDatabase), factoryKind(kind), bindings(carBindings) {
    if (kind == Kind::carFactory && !bindings)
        throw std::invalid_argument("CCarFactory registers its compositions with the vehicle scene bindings.");
}

RetailColladaSceneFactory::~RetailColladaSceneFactory() = default;

std::shared_ptr<RetailActorScene> RetailColladaSceneFactory::constructScene(const std::string &name) {
    if (name.empty() || name.find('\0') != std::string::npos)
        throw std::invalid_argument("CColladaDatabase::constructScene of an empty or embedded-NUL name.");
    // One CResFileManager load per name.
    auto &resource = loaded[name];
    if (!resource)
        resource = RetailActorLoadedResource::load(files, name);
    std::shared_ptr<RetailActorScene> scene;
    try {
        // CGameFactory::createNode 0x2dbf59 / CCarFactory::createNode 0x30a6a1 (billboard SNodes), and the
        // shared CColladaFactory particle/force/light creators (OG-231).
        scene = std::make_shared<RetailActorScene>(resource, factoryKind == Kind::carFactory
                                                                 ? RetailActorNodeFactory::carFactory
                                                                 : RetailActorNodeFactory::gameFactory);
    } catch (const std::exception &e) {
        throw std::runtime_error("CColladaDatabase::constructScene(\"" + name + "\"): " + e.what());
    }
    for (auto it = built.begin(); it != built.end();)
        it = it->second.expired() ? built.erase(it) : std::next(it);
    // constructScene(true) const 0x297dac..0x297dce: constructAnimator() const over the same
    // resource, then root->addAnimator (vt+0x7c) and drop. It runs after constructScene() const,
    // so before the CCarFactory composition below (the composition is the native owner of the
    // createSkinNode / createMorph state that constructScene() const built). Both factories run it
    // (OG-246): the CGameFactory pool scenes' CColorCommonVirtual material tracks (properties 21..25)
    // and CFloat emitter tracks (28..46) are RetailColladaAnimator classes; a track class that is still
    // unported throws from the construction (readCityAnimationLibrary / RetailColladaAnimator).
    animators.attachSceneAnimator(*scene, name);
    // OG-402: the scene's deformation composition, the native owner of the CColladaSkinnedMesh / CMorphingMesh
    // state constructScene() const built through the factory's createSkin (vt+0x3c) / createMorph (vt+0x1c).
    // CGameFactory's vtable 0x4a8ae8 overrides only the destructors and createNode 0x2dbf59: createMorph
    // 0x29d27d, createSkinNode and createSkin 0x29d061 are CColladaFactory's (vtable 0x4999d0), so its skins and
    // morphs are the DefaultFactory deferred composition. CCarFactory (vtable 0x4ab2e8) overrides createMorph
    // 0x3092b5 and createSkinNode 0x309359 (the eager CCarMorphingMesh, CustomSkinnedMeshSceneNode).
    // The returned reference shares the composition's ownership of the scene: they die together.
    auto composition = RetailActorDeformationPipeline::create(
        scene, factoryKind == Kind::carFactory ? RetailColladaFactory::carFactory : RetailColladaFactory::defaultFactory);
    if (factoryKind == Kind::carFactory)
        bindings->registerComposition(composition);
    auto *raw = scene.get();
    scene.reset();
    std::shared_ptr<RetailActorScene> owned(composition, raw);
    built[raw] = owned;
    return owned;
}

std::shared_ptr<RetailActorScene> RetailColladaSceneFactory::constructNode(const std::string &scene,
                                                                          const std::string &node) {
    if (scene.empty() || scene.find('\0') != std::string::npos || node.find('\0') != std::string::npos)
        throw std::invalid_argument("CColladaDatabase::constructNode of an empty or embedded-NUL name.");
    // CCarFactory has no constructNode caller; its subtree would need the CarFactory composition
    // (createSkinNode 0x309359 / createMorph 0x3092b5) of a partial scene.
    if (factoryKind == Kind::carFactory)
        throw std::logic_error("CColladaDatabase::constructNode(\"" + scene + "\", \"" + node +
                               "\", CCarFactory) 0x2971c9: the CarFactory composition of one SNode subtree is "
                               "not ported.");
    // 0x2971c9: the same CResFileManager load as constructScene (byte +0x18 cleared around it), a
    // CColladaDatabase(resource, factory), constructNode(const char*) const 0x2970d0 and
    // ~CColladaDatabase. Unlike constructScene(name, factory) 0x297ddd there is no
    // constructScene(bool) 0x297d8d: no constructAnimator and no root addAnimator.
    auto &resource = loaded[scene];
    if (!resource)
        resource = RetailActorLoadedResource::load(files, scene);
    std::shared_ptr<RetailActorScene> root;
    try {
        root = RetailActorScene::constructNode(resource, RetailActorNodeFactory::gameFactory, node);
    } catch (const std::exception &e) {
        throw std::runtime_error("CColladaDatabase::constructNode(\"" + scene + "\", \"" + node + "\"): " + e.what());
    }
    if (!root)
        return nullptr; // getNode found no such SNode: the original returns NULL.
    for (auto it = built.begin(); it != built.end();)
        it = it->second.expired() ? built.erase(it) : std::next(it);
    // OG-402: the subtree's skins and morphs come from the same CGameFactory createSkin / createMorph (CColladaFactory's,
    // see constructScene): the DefaultFactory composition owns them, sharing the subtree root's ownership.
    auto composition = RetailActorDeformationPipeline::create(root, RetailColladaFactory::defaultFactory);
    auto *raw = root.get();
    root.reset();
    std::shared_ptr<RetailActorScene> owned(composition, raw);
    built[raw] = owned;
    return owned;
}

std::shared_ptr<RetailActorScene> RetailColladaSceneFactory::owner(const RetailActorScene &scene) const {
    const auto found = built.find(&scene);
    return found == built.end() ? nullptr : found->second.lock();
}

// ---------------------------------------------------------------- OG-280: the K08 RetailVehicleHost facade
// HOST_INVENTORY.md K08 facade: every row forwarded to the session part that implements it (the forwarding
// the world-session test rig did before OG-280). K08 RetailWorldVehicleScene (scene, material, sound
// teardown), K09 RetailWorldVehiclePhysics (lights, doors, Load tail, the ~Vehicle Player rows), K10
// RetailWorldVehicleWorld (PlayerTest statistics, ScriptManager, EventManager, Explosion, the AI target),
// K12 RetailWorldSound, K13 RetailWorldAchievements and K45 RetailWorldVehicleAttributes. A part built after
// the facade (the K13 achievements, after the loader) is reached only through the session's accessor at the
// call.
struct RetailWorldSession::VehicleHost final : RetailVehicleHost {
    RetailWorldSession &s;
    explicit VehicleHost(RetailWorldSession &session) : s(session) {}
    // ---- K45 (RetailWorldVehicleAttributes, OG-196)
    std::unique_ptr<RetailVehiclePhysicAttributes> createPhysicAttributes(RetailVehicle &v, int count, b2Body &body) override {
        return s.vehicleAttributes().createPhysicAttributes(v, count, body);
    }
    // ---- K09 (RetailWorldVehiclePhysics)
    RetailVehicle *playerVehicle() override { return s.vehiclePhysics().playerVehicle(); }
    bool hasLightMounts(RetailVehicle &v) override { return s.vehiclePhysics().hasLightMounts(v); }
    std::array<RetailVehiclePoint, 2> lightMountOffsets(RetailVehicle &v) override { return s.vehiclePhysics().lightMountOffsets(v); }
    void toggleInterior(RetailVehicle &v, bool on) override { s.vehiclePhysics().toggleInterior(v, on); }
    void enableBackfaceCulling(RetailVehicle &v, bool on) override { s.vehiclePhysics().enableBackfaceCulling(v, on); }
    void setWheelsVisible(RetailVehicle &v, bool on) override { s.vehiclePhysics().setWheelsVisible(v, on); }
    std::int32_t lrand48() override { return s.vehiclePhysics().lrand48(); }
    std::int32_t carSoundMode(RetailVehicle &v) override { return s.vehiclePhysics().carSoundMode(v); }
    std::uint32_t realTime() override { return s.vehiclePhysics().realTime(); }
    void vehicleDeactivated(RetailVehicle &v) override { s.vehiclePhysics().vehicleDeactivated(v); }
    void startCarSounds(RetailVehicle &v) override { s.vehiclePhysics().startCarSounds(v); }
    void setNodeRotation(RetailVehicle &v, RetailVehicleNode n, const RetailSceneQuaternion &q) override {
        s.vehiclePhysics().setNodeRotation(v, n, q);
    }
    // OG-197 continuation: the light / siren tail, _resetLights, enableSkinning, the ~Vehicle Player rows.
    void resetLights(RetailVehicle &v) override { s.vehiclePhysics().resetLights(v); }
    float rearDamage(RetailVehicle &v) override { return s.vehiclePhysics().rearDamage(v); }
    void setLightMounts(RetailVehicle &v, const RetailVehiclePoint &rear, const RetailVehiclePoint &front) override {
        s.vehiclePhysics().setLightMounts(v, rear, front);
    }
    void selectLights(RetailVehicle &v, std::int32_t direction) override { s.vehiclePhysics().selectLights(v, direction); }
    void lightsOff(RetailVehicle &v) override { s.vehiclePhysics().lightsOff(v); }
    void siren(RetailVehicle &v, bool on) override { s.vehiclePhysics().siren(v, on); }
    void enableSkinning(RetailVehicle &v, bool on) override { s.vehiclePhysics().enableSkinning(v, on); }
    const RetailVehicle *playerMoveTarget() override { return s.vehiclePhysics().playerMoveTarget(); }
    bool playerVehicleIs(const RetailVehicle &v) override { return s.vehiclePhysics().playerVehicleIs(v); }
    bool playerMoveTargetIs(const RetailVehicle &v) override { return s.vehiclePhysics().playerMoveTargetIs(v); }
    void playerLeaveDestroyedVehicle() override { s.vehiclePhysics().playerLeaveDestroyedVehicle(); }
    void playerStopMovingTo() override { s.vehiclePhysics().playerStopMovingTo(); }
    RetailTrailManager &trailManager() override { return s.vehiclePhysics().trailManager(); }
    // ---- K12 (RetailWorldSound, OG-199)
    bool isSoundPlaying(std::int32_t id) override { return s.sound().vehicleIsSoundPlaying(id); }
    std::int32_t playSound(std::int32_t id, bool loop, bool flag) override { return s.sound().vehiclePlaySound(id, loop, flag); }
    void stopSoundChannel(std::int32_t id, std::int32_t channel, std::int32_t fadeMs) override {
        s.sound().vehicleStopSoundChannel(id, channel, fadeMs);
    }
    void setSoundSourcePosition(std::int32_t id, std::int32_t channel, const RetailVehiclePoint &p) override {
        s.sound().vehicleSetSoundSourcePosition(id, channel, p);
    }
    // ---- K13 (RetailWorldAchievements)
    void recordOnJump(std::int32_t flags) override { s.achievements().recordOnJump(flags); }
    void recordVehicleSpeed(std::int32_t kph) override { s.achievements().recordVehicleSpeed(kph); }
    void recordDamage(std::int32_t damage) override { s.achievements().recordDamage(damage); }
    void recordDestroyedVehicle(RetailVehicle &v) override { s.achievements().recordDestroyedVehicle(v); }
    // ---- K10 (RetailWorldVehicleWorld, OG-198)
    void driftFinished() override { s.vehicleWorld().driftFinished(); }
    void jumpFinished() override { s.vehicleWorld().jumpFinished(); }
    void addDistanceDriven(float d) override { s.vehicleWorld().addDistanceDriven(d); }
    void addCurrentDriftDistance(float d) override { s.vehicleWorld().addCurrentDriftDistance(d); }
    void addCurrentJumpDistance(float d) override { s.vehicleWorld().addCurrentJumpDistance(d); }
    void killPlayer() override { s.vehicleWorld().killPlayer(); }
    void raiseVehicleEvent(RetailVehicle &v, std::int32_t type) override { s.vehicleWorld().raiseVehicleEvent(v, type); }
    void taggedKilled() override { s.vehicleWorld().taggedKilled(); }
    bool blockingCommandsSkipped() override { return s.vehicleWorld().blockingCommandsSkipped(); }
    void drawExplosion(const RetailVehiclePoint &p, const RetailVehiclePoint &size) override {
        s.vehicleWorld().drawExplosion(p, size);
    }
    void applyExplosionDamage(RetailVehicle &v, const RetailVehiclePoint &p, float r, std::int32_t d) override {
        s.vehicleWorld().applyExplosionDamage(v, p, r, d);
    }
    bool canSeeLevelObject(RetailVehicle &v, RetailLevelObject &t, RetailVehiclePoint &p) override {
        return s.vehicleWorld().canSeeLevelObject(v, t, p);
    }
    float objectSpeed(RetailLevelObject &o) override { return s.vehicleWorld().objectSpeed(o); }
    std::int32_t randomizerRand() override { return s.vehicleWorld().randomizerRand(); }
    const RetailLevelObject *playerUnknown312() override { return s.vehicleWorld().playerUnknown312(); }
    bool playerUnknown372() override { return s.vehicleWorld().playerUnknown372(); }
    // ---- K08 (RetailWorldVehicleScene, OG-193): the load-reached rows and the scene / sound teardown
    const RetailLevelObject *player() override { return s.vehicleScene().player(); }
    std::shared_ptr<RetailActorSceneAnimator> constructAnimator(const std::string &resource) override {
        return s.vehicleScene().constructAnimator(resource);
    }
    const void *animatorTimeline(RetailActorSceneAnimator &animator) override { return s.vehicleScene().animatorTimeline(animator); }
    const void *texture(const std::string &name) override { return s.vehicleScene().texture(name); }
    void *rootRecord(RetailActorScene &scene) override { return s.vehicleScene().rootRecord(scene); }
    std::unique_ptr<RetailActorAnimationSceneHost> sceneOperations(RetailVehicle &v, RetailActorScene &scene) override {
        return s.vehicleScene().sceneOperations(v, scene);
    }
    RetailScenePoolFactory &gameFactory() override { return s.vehicleScene().gameFactory(); }
    CarSoundCallbacks &carSoundCallbacks() override { return s.vehicleScene().carSoundCallbacks(); }
    bool hasNode(RetailVehicle &v, RetailVehicleNode n) override { return s.vehicleScene().hasNode(v, n); }
    void setVisible(RetailVehicle &v, RetailVehicleNode n, bool on) override { s.vehicleScene().setVisible(v, n, on); }
    void setMaterialType(RetailVehicle &v, RetailVehicleNode n, std::int32_t t) override { s.vehicleScene().setMaterialType(v, n, t); }
    void setMaterialFlag(RetailVehicle &v, RetailVehicleNode n, std::int32_t f, bool on) override {
        s.vehicleScene().setMaterialFlag(v, n, f, on);
    }
    void setAlpha(RetailVehicle &v, RetailVehicleNode n, std::uint8_t a, std::int32_t c) override { s.vehicleScene().setAlpha(v, n, a, c); }
    void setColor(RetailVehicle &v, RetailVehicleNode n, std::uint32_t a, std::int32_t c) override { s.vehicleScene().setColor(v, n, a, c); }
    void setMaterialFiltering(RetailVehicle &v, RetailVehicleNode n, bool b, bool t) override {
        s.vehicleScene().setMaterialFiltering(v, n, b, t);
    }
    void resetTransform(RetailVehicle &v, RetailVehicleNode n) override { s.vehicleScene().resetTransform(v, n); }
    std::optional<RetailVehicleTimeline> timeline(RetailVehicle &v, RetailVehicleNode n) override { return s.vehicleScene().timeline(v, n); }
    void jumpTimeline(RetailVehicle &v, RetailVehicleNode n, std::int32_t t) override { s.vehicleScene().jumpTimeline(v, n, t); }
    void setTimelineScale(RetailVehicle &v, RetailVehicleNode n, float scale) override {
        s.vehicleScene().setTimelineScale(v, n, scale);
    }
    void startExplosionAnimation(RetailVehicle &v) override { s.vehicleScene().startExplosionAnimation(v); }
    void removeExplosionAnimation(RetailVehicle &v) override { s.vehicleScene().removeExplosionAnimation(v); }
    void stopSound(std::int32_t id) override { s.vehicleScene().stopSound(id); }
    void saveAndStopRadio(RetailVehicle &v) override { s.vehicleScene().saveAndStopRadio(v); }
    void stopCarSounds(RetailVehicle &v) override { s.vehicleScene().stopCarSounds(v); }
    void updateCarSounds(RetailVehicle &v, float pitch, std::uint32_t gear) override { s.vehicleScene().updateCarSounds(v, pitch, gear); }
    void vehicleDestroyed(RetailVehicle &v) override { s.vehicleScene().vehicleDestroyed(v); }
    void displayOnMinimap(RetailVehicle &v, bool on, bool animate) override { s.vehicleScene().displayOnMinimap(v, on, animate); }
    void destroyCarSounds(RetailVehicle &v) override { s.vehicleScene().destroyCarSounds(v); }
    void dropExplosionAnimator(RetailVehicle &v) override { s.vehicleScene().dropExplosionAnimator(v); }
    void setNodePosition(RetailVehicle &v, RetailVehicleNode n, const RetailVehiclePoint &p) override {
        s.vehicleScene().setNodePosition(v, n, p);
    }
    void setTimelineLoop(RetailVehicle &v, RetailVehicleNode n, bool loop) override { s.vehicleScene().setTimelineLoop(v, n, loop); }
    void addPooledChild(RetailVehicle &v, RetailActorSceneNode &mount, RetailActorScene &child) override {
        s.vehicleScene().addPooledChild(v, mount, child);
    }
    // ---- K09: the door, Load-tail, shadow and last-hit rows (RetailWorldVehiclePhysics)
    void setDoorSoundSuppression(RetailVehicle &v, std::int32_t value) override {
        s.vehiclePhysics().setDoorSoundSuppression(v, value);
    }
    bool isDoorOpened(RetailVehicle &v, bool left) override { return s.vehiclePhysics().isDoorOpened(v, left); }
    bool doorInTransition(RetailVehicle &v, bool left) override { return s.vehiclePhysics().doorInTransition(v, left); }
    void closeDoor(RetailVehicle &v, bool left) override { s.vehiclePhysics().closeDoor(v, left); }
    void setBodyTexture(RetailVehicle &v, bool damaged) override { s.vehiclePhysics().setBodyTexture(v, damaged); }
    void loadScene(RetailVehicle &v, RetailActorScene &scene, const CityVehicleDefinition &d) override {
        s.vehiclePhysics().loadScene(v, scene, d);
    }
    void finishLoadScene(RetailVehicle &v, RetailActorScene &scene) override { s.vehiclePhysics().finishLoadScene(v, scene); }
    void removeShadow(RetailVehicle &v) override { s.vehiclePhysics().removeShadow(v); }
    std::vector<RetailCharacterLastHitVehicle *> characterLastHitVehicles() override {
        return s.vehiclePhysics().characterLastHitVehicles();
    }
    RetailCharacterLastHitVehicle &playerLastHitVehicle() override { return s.vehiclePhysics().playerLastHitVehicle(); }
};

RetailVehicleHost &RetailWorldSession::vehicleHost() { return *vehicleHostPart; }

// ---------------------------------------------------------------- OG-280: K17's other-cluster parts
// K20 (RetailNpcSeatPart): the Character vehicle transitions of an NPC.
struct RetailWorldSession::NpcSeatPart final : RetailNpcSeatPart {
    RetailWorldSession &s;
    explicit NpcSeatPart(RetailWorldSession &session) : s(session) {}
    // OG-350: Character::enterVehicle 0x2f50c9 / getOutOfVehicle 0x2f4ead, the retail_character_vehicle.h bodies
    // over the NPC through the K19 bindings (RetailWorldNpcCombatBindings::Transition).
    void enterVehicle(RetailNpc &npc, bool left, bool getIn, bool waitForDoor) override {
        s.npcCombatBindings().enterVehicle(npc, left, getIn, waitForDoor);
    }
    void getOutOfVehicle(RetailNpc &npc, bool left, bool markExit) override {
        s.npcCombatBindings().getOutOfVehicle(npc, left, markExit);
    }
    // Character::initPhysic 0x2f449a..0x2f44aa: PhysicAttributes::SetPhysicInfo 0x31eb15(vehicle +24 -> +8
    // PhysicInfo[0], 0) on the NPC's PhysicAttributes: the K20 Vehicle behind the +188 seat, its K45 controller
    // (RetailHeightController::setPhysicInfo, as the K06 PlayerTest::stopDriving row).
    void copyVehiclePhysicInfo(RetailNpc &, RetailCharacterVehicle &seat, RetailCharacterPhysics &physics) override {
        auto &vehicle = s.npcVehiclesPart.vehicle(seat);
        auto *attributes = vehicle.physicAttributesObject();
        if (!attributes)
            throw std::logic_error("Character::initPhysic 0x2f449a: Vehicle physicAttributes (+0x18) is NULL "
                                   "(original NULL dereference of its +8 PhysicInfo, SetPhysicInfo 0x31eb15).");
        const auto &info = s.vehicleAttributes().heightController(*attributes).state(0);
        physics.actor().heightController().setPhysicInfo(info, 0);
    }
};
// K29 (RetailNpcScriptPart): ScriptManager::taggedKilled 0x33cfed on the session's ScriptManager (the K10
// part's body of the same original, RetailWorldVehicleWorld::taggedKilled).
struct RetailWorldSession::NpcScriptPart final : RetailNpcScriptPart {
    RetailWorldSession &s;
    explicit NpcScriptPart(RetailWorldSession &session) : s(session) {}
    void taggedKilled() override { s.vehicleWorld().taggedKilled(); }
};

// ---------------------------------------------------------------- OG-280: the K21 AI's dependencies
RetailWorldSessionAiParts::RetailWorldSessionAiParts(std::function<RetailWorldSession *()> resolve)
    : current(std::move(resolve)) {
    if (!current)
        throw std::invalid_argument("RetailWorldSessionAiParts needs the session it forwards to.");
}

RetailWorldSession &RetailWorldSessionAiParts::session(const char *row) {
    auto *s = current();
    if (!s)
        throw std::logic_error(std::string(row) + " (K21 AI dependency) before the world session exists.");
    return *s;
}

RetailWorldAiDependencies RetailWorldSessionAiParts::dependencies() {
    return RetailWorldAiDependencies{*this, *this, *this,
                                     [this]() -> RetailPlayerObjectHost & {
                                         auto *host = session("the K04 Player host").playerHost();
                                         if (!host)
                                             throw std::logic_error("RetailWorldAi reached the Player host before "
                                                                    "GS3DStuff::load step 9");
                                         return *host;
                                     },
                                     *this, *this, *this};
}

RetailNpcCombatContext RetailWorldSessionAiParts::combat(RetailNpc &npc) {
    return session("NPC combat context").npcHost().combat(npc);
}
// OG-349: Character::show 0x2f4659 is RetailCharacter::show (the NPC's own +4 / scene / +188 seat / GOM list).
void RetailWorldSessionAiParts::show(RetailNpc &npc) { npc.show(); }
void RetailWorldSessionAiParts::getOutOfVehicle(RetailNpc &npc, bool a, bool b) {
    session("Character::getOutOfVehicle 0x2f4ead").npcHost().getOutOfVehicle(npc, a, b);
}
std::shared_ptr<RetailNpcVehicle> RetailWorldSessionAiParts::npcVehicle(RetailVehicle &vehicle) {
    return session("Vehicle as Character +188").npcVehicles().npcVehicle(vehicle);
}
RetailVehicle &RetailWorldSessionAiParts::vehicle(RetailCharacterVehicle &seat) {
    return session("Vehicle of a Character +188 seat").npcVehicles().vehicle(seat);
}
RetailHeightController &RetailWorldSessionAiParts::heightController(RetailVehiclePhysicAttributes &attributes) {
    return session("Vehicle PhysicAttributes height owner").vehicleAttributes().heightController(attributes);
}
bool RetailWorldSessionAiParts::canSeeLevelObject(RetailLevelObject &self, RetailLevelObject &other, RetailAiPoint &point) {
    return session("LevelObject::canSeeLevelObject 0x317381").levelObjectSight().canSeeLevelObject(self, other, point);
}
bool RetailWorldSessionAiParts::castRay(RetailLevelObject &self, const RetailAiPoint &start, const RetailAiPoint &direction,
                                        RetailAiPoint &point, RetailAiPoint &normal, RetailLevelObject *&object,
                                        bool detailed) {
    return session("LevelObject::CastRay 0x3179d5")
        .levelObjectSight()
        .castRay(self, start, direction, point, normal, object, detailed);
}
void RetailWorldSessionAiParts::playCombatSfx(std::int32_t id) {
    session("SoundManager::playEx 0x352b69 (NPC::triggerCombatSFX)").sound().playCombatSfx(id);
}

// ---------------------------------------------------------------- the frontier host
// The RetailWorldLoadHost RetailSessionHost forwards steps 0..6, 9 and 10 to (retail_session.h).
// The methods RetailSessionHost owns itself are never called through the frontier by the session;
// they forward to the session host (the same world), so the frontier is a complete host.
struct RetailWorldSession::Frontier final : RetailWorldLoadHost {
    RetailWorldSession &s;
    explicit Frontier(RetailWorldSession &session) : s(session) {}
    RetailSessionHost &session() { return *s.sessionHost; }

    // ---- session-owned (steps 0, 7, 8, 10 CleanNode, 11..13)
    void loadPerformanceProfile(const char *path) override { session().loadPerformanceProfile(path); }
    void addMaterialRenderer() override { session().addMaterialRenderer(); }
    void createSkyBox(const char *path) override { session().createSkyBox(path); }
    void createSunGlow(const char *path) override { session().createSunGlow(path); }
    void cleanNode(RetailActorScene *scene) override { session().cleanNode(scene); }
    void setScriptDebug(bool value) override { session().setScriptDebug(value); }
    void loadMissions(const char *path) override { session().loadMissions(path); }
    bool mainMenuGameContinue() override { return session().mainMenuGameContinue(); }
    void loadScript(const char *path, bool continuing) override { session().loadScript(path, continuing); }
    void loadHighlights(const char *path) override { session().loadHighlights(path); }
    void loadBloodObjects(const char *a, const char *b) override { session().loadBloodObjects(a, b); }
    void setScriptPlayer() override { session().setScriptPlayer(); }
    void cameraEnterPlayerMode() override { session().cameraEnterPlayerMode(); }
    void createBulletManager() override { session().createBulletManager(); }
    void createTrailManager() override { session().createTrailManager(); }
    void setFog() override { session().setFog(); }
    void setOrientation() override { session().setOrientation(); }
    void wantedLevelManager() override { session().wantedLevelManager(); }
    void allocSoundBuffers() override { session().allocSoundBuffers(); }
    bool inCinematic() override { return session().inCinematic(); }
    void setCameraTouchScreenInputs(bool value) override { session().setCameraTouchScreenInputs(value); }
    void setDrawAll(bool value) override { session().setDrawAll(value); }
    void initControls() override { session().initControls(); }
    bool controlsLocked() override { return session().controlsLocked(); }
    void unlockControls() override { session().unlockControls(); }
    std::int32_t playlist() override { return session().playlist(); }
    void initIPod() override { session().initIPod(); }
    void useIPodRadio() override { session().useIPodRadio(); }
    void setPlaylist(std::int32_t value) override { session().setPlaylist(value); }

    // ---- K01: step 1
    void setDriverOption(std::int32_t option, bool value) override {
        s.o.driverOptions.setOption(static_cast<std::uint32_t>(option), value);
    }
    std::uint32_t realTime() override { return s.deviceTimer.getRealTime(); }
    void setTargetFrameRate(std::int32_t value) override { s.o.targetFrameRate = value; } // Application +0x58

    // ---- K01: step 3, GS3DStuff::loadCityVisual 0x2df2e5 = loadCityPart 0x2df1f5(descriptor, city).
    // The parts are decoded by the native city loader (city_assets loadCityAssets: the same
    // cityparts.array order, each WorldDescriptor, its scene and xref libraries); each call takes
    // the next part and requires the driver's descriptor to be that part's.
    void loadCityVisual(const RetailWorldDescriptor &d) override {
        if (!s.cityAssets)
            s.cityAssets = std::make_unique<CityAssets>(loadCityAssets(s.o.files));
        const auto &districts = s.cityAssets->districts;
        if (s.visualPartCount >= districts.size())
            throw std::logic_error("GS3DStuff::loadCityVisual called for more parts than cityparts.array lists.");
        const auto &part = districts[s.visualPartCount];
        if (static_cast<std::uint32_t>(d.flags) != part.flags || withoutDot(d.objectsPath) != withoutDot(part.objectsPath) ||
            withoutDot(d.scenePath) != withoutDot(part.scene.path) || withoutDot(d.unknown20) != withoutDot(part.additionalPath))
            throw std::runtime_error("GS3DStuff::loadCityVisual: descriptor " + d.objectsPath +
                                     " is not city part " + std::to_string(s.visualPartCount) + " of the decoded city.");
        // OG-373: loadCityPart 0x2df1f5 on the live city scene: constructScene, the material statements and
        // AddXRef, then, while GS3DStuff::city is NULL, addEmptySceneNode(NULL, -1) 0x2df2c8 (OG-366: a root
        // child), then city->addChild(part) 0x2df2a0. A part whose constructScene is NULL returns first.
        if (!s.cityScenePart)
            s.cityScenePart = std::make_unique<RetailCityScene>(*s.cityAssets);
        const auto created = s.cityScenePart->loadPart(s.visualPartCount);
        ++s.visualPartCount;
        if (created)
            s.boundaryHost->addCityNode(*s.cityScenePart);
    }

    // ---- K01: step 4, the city build (VISIBILITY.md, BATCH_GRID.md): the sun node, lights to the
    // root, SetMaterialTypeCondition x2, OctTreeAABB(city, 20), SetVisibility, setBatchRoot,
    // collectAllNodes, compileBatch, toggleCullBatch.
    void buildCity() override {
        if (!s.cityAssets || s.visualPartCount != s.cityAssets->districts.size())
            throw std::logic_error("GS3DStuff::load step 4 before every city part's loadCityVisual.");
        if (s.visibility)
            throw std::logic_error("GS3DStuff::load step 4 ran twice.");
        if (!s.cityScenePart || !s.cityScenePart->hasCityNode())
            throw std::runtime_error("No retail city part constructed a scene.");
        // OG-373: the live city scene's step-4 effects (lights to the root, BuildRootNodes, SetVisibility), under
        // the root as it is now (its stored absolute matrix and flags; load steps run between root walks).
        const auto &root = s.actorGraph.root();
        RetailCityScene::RootParent rootParent;
        rootParent.absolute = root.absolute();
        rootParent.changed = (root.transformFlags() & 0x40u) != 0;
        rootParent.identity = root.absoluteIdentityHint();
        s.visibility = std::make_unique<RetailVisibilityWorld>(s.cityScenePart->buildWorld(rootParent));
        // OG-366 / OG-373: the lights' root addChild (0x2dfd50), BuildRootNodes' billboard roots (0x2dbda8),
        // setBatchRoot 0x2dfde4 and collectAllNodes 0x2dfdf4 over the root's one Children list.
        s.boundaryHost->buildCityRoot(*s.cityScenePart, *s.visibilityHostPart);
        s.batches = std::make_unique<RetailBatchCityStream>(
            retailBatchCityStream(*s.cityAssets, *s.visibility, s.o.windowWidth)); // OG-508: sWindowWidth (sorts above 800)
        // OG-400: compileBatch's drawAll also runs both step-4 lights' OnRegisterSceneNode 0x259335 (snapshot entries)
        // on the session's scene manager, with +0x230 = (0, 0, 0) (no active camera before load step 5): their 2 pass-1
        // entries stay on +0x174 (SCENE_MANAGER.md "OG-400").
        s.boundaryHost->compileDrawAllRegisterLights();
        // compileBatch's drawAll releases every registered node: CleanParents 0x2d7efd on the live scene.
        s.cityScenePart->detachCompiled(s.batches->registeredNodes);
        // OG-373: when the climb emptied the city node, remove() takes it off the root (the retail city keeps
        // children after the compile, so there it stays).
        s.boundaryHost->releaseCompiledCity();
        s.grid = std::make_unique<RetailBatchGrid>(s.batches->draws);
        // OG-381: compileBatch's CBatchGridSceneNode (+0x3d8): the root's addChild 0x2d957e, setVisible,
        // setAutomaticCulling(2). Its root addChild precedes the compile's CleanParents in the original; the city
        // node's removal above does not move it in the root's list.
        s.boundaryHost->attachBatchGrid(*s.grid);
        // OG-387: toggleCullBatch 0x2dfe0a, then getRenderableNodeList()->used = 0 (0x2dfe18): the collectAllNodes
        // snapshot is emptied; +0x3ac is updateVisibility's list from then on.
        s.boundaryHost->clearRenderableList();
        s.tree = std::make_unique<RetailVisibilityOctTree>(s.visibility->roots.roots, 20);
        // OG-279: the CollisionBodyDefs step 3's CreateStaticBodies 0x2ddf79 calls built (AddXRef).
        s.collisionBodiesPart = std::make_unique<RetailGs3dCollisionBodies>(
            *s.visibility, retailGs3dCreateStaticBodiesID(), s.physicsWorld.world());
    }

    // ---- K01: step 5
    void createAllSpawnInstances(RetailGameObjectManager &manager) override {
        if (!s.spawnSystem || &manager != s.worldLoader->manager())
            throw std::logic_error("SpawnPoint::CreateAllSpawnInstances before the manager's spawn system is bound.");
        s.spawnSystem->createAllSpawnInstances(); // 0x3065e5
    }
    // CameraManager::getInstance 0x332539 (twice), getCamera 0x331dd5 ()->setFarValue (vt+0x144).
    void setCameraFarValue(float value) override {
        s.boundaryHost->addCameraNode(); // OG-366: the first getInstance 0x2dfee6's addCameraSceneNode: a root child
        s.o.camera.node.setFarValue(value); // vt+0x144: the store, then recalculateProjectionMatrix (OG-382)
    }

    // ---- K01: step 6
    // constructScene(path, DefaultFactory), PhysicAttributes::CreateNeighborTris 0x31cc69(node, 0):
    // the first recognized mesh node (0x6d656164 / 0x73656164) is the global heightmap, stored
    // into s_heightmap at 0x31ccdc (HEIGHT_INITIALIZATION.md). OG-325: the native binding is that
    // constructed scene: the retained node carries its loaded absolute translation, which the
    // height queries add to every triangle vertex (getAbsolutePosition vt+0xb8, e.g. 0x31b502).
    // Before the type test (0x31cc78) each visited node, pre-order, runs vt+0xd0
    // ISceneNode::updateAbsolutePosition(false) 0x273140: AbsoluteTransformation = parent's absolute
    // * relative (flags 0x200 / 0x40 set, 0x80 cleared). RetailHeightSceneBinding composes every
    // node's absolute the same way (parent absolute * relative) when it is built, so that state is
    // present; the flag words are not modelled because no height query reads them.
    void createNeighborTris(const char *path) override {
        if (s.heightmap)
            throw std::logic_error("PhysicAttributes::CreateNeighborTris ran twice.");
        auto scene = loadCityScene(s.o.files, withoutDot(path));
        if (scene.meshes.size() != 1)
            throw std::runtime_error("The world heightmap " + scene.path + " must hold exactly one mesh.");
        s.heightmap = std::make_unique<RetailHeightSceneBinding>(std::move(scene));
    }
    // PhysicAttributes::LoadArrays 0x319ed5: the eight neighbor lanes, the triangle flags, the
    // MATERIAL_TYPE_* buffer ids, the cliff maps and the overlaps; then the shared terrain context.
    void loadArrays(const char *path) override {
        if (!s.heightmap)
            throw std::logic_error("PhysicAttributes::LoadArrays before CreateNeighborTris (no heightmap).");
        if (s.heightTerrain)
            throw std::logic_error("PhysicAttributes::LoadArrays ran twice.");
        if (withoutDot(path) != "nav_mesh_arrays.bin")
            throw std::invalid_argument("PhysicAttributes::LoadArrays: the native reader opens nav_mesh_arrays.bin.");
        const auto &node = s.heightmap->globalHeightmap();
        s.worldNavigation = loadCityNavigation(s.o.files, *node.mesh);
        // The eight freads into MATERIAL_TYPE_ROAD .. DEATH_WATER (retail_physic_material_types.h).
        const auto &material = s.worldNavigation.materialBuffers;
        for (std::size_t i = 0; i < material.size(); ++i)
            s.materialTypeTable.value[i] = static_cast<std::int32_t>(material[i]);
        // The terrain over the s_heightmap node itself (raw box, absolute translation, children),
        // not the bare mesh at a zero placement.
        s.heightTerrain = std::make_unique<RetailHeightTerrain>(node, s.worldNavigation);
    }
    // InitWorld 0x31a951's `new ContactListener` / `new ContactFilter`.
    b2ContactListener &contactListener() override { return *s.listener; }
    b2ContactFilter &contactFilter() override { return *s.filter; }
    // Last/Visible collision, scene-node and spawn-point arrays (newPointerArray x5): the arrays of
    // the updateVisibility pass over the step-4 tree.
    void allocateVisibilityArrays() override {
        if (!s.tree)
            throw std::logic_error("GS3DStuff::load step 6 visibility arrays before the step-4 OctTreeAABB.");
        if (s.pass)
            throw std::logic_error("GS3DStuff::load step 6 visibility arrays allocated twice.");
        s.pass = std::make_unique<RetailVisibilityPass>(*s.tree);
    }

    // ---- K01: step 9
    // new PlayerTest(s_world) 0x303701 (retailWorldLoadCreatePlayer, OG-158). The Player borrows the
    // WeaponManager (Application +0x50 in the original, created by Application::Init 0x2d5676; see
    // the `weapons` member for the native lifetime).
    std::uint8_t createPlayer(b2World &world) override {
        if (&world != &s.physicsWorld.world())
            throw std::logic_error("PlayerTest(b2World*) with a world other than PhysicAttributes::s_world.");
        if (s.playerTest)
            throw std::logic_error("GS3DStuff::load step 9 ran twice (the original leaks the first Player).");
        if (!s.weaponGameObjects || !s.heightTerrain)
            throw std::logic_error("PlayerTest before the manager owners (step 2) or the terrain (step 6).");
        s.weapons = std::make_unique<RetailWeaponManager>(s.weaponAmmo, *s.weaponGameObjects, *s.weaponHostPart,
                                                          *s.weaponManagerHostPart); // K14 (OG-210)
        // CHudManager reads Application +0x50 (switchWeapon); it exists before any HUD call.
        s.worldHud->bindWeaponManager(s.weapons.get());
        s.playerCharacterWorld.reset(new RetailCharacterWorld{s.worldLoader->manager()->world(), s.character,
                                                              *s.npcHostPart, s.o.random, s.weaponAmmo,
                                                              s.o.reloadSound});
        // OG-190 (K04): the production Player host over the step-9 owners. PlayerTest::_SetTarget
        // reaches the K03 RetailWorldPlayerTargets (EventManager, WeaponManager, CameraManager,
        // Lock::s_lock) through targetWorld().
        s.targetCamera = std::make_unique<RetailWorldTargetCamera>(s.o.camera, s.sessionHost->playerCameraHost());
        s.playerTargetHost = std::make_unique<RetailWorldPlayerTargets>(s.sessionHost->events(), *s.weapons,
                                                                        *s.targetCamera, s.o.playerCombat,
                                                                        *s.lockInstance);
        s.playerContextPart = std::make_unique<RetailWorldPlayerContext>(RetailWorldPlayerContextOwners{
            s.o.files, s.o.driver.textures, s.deviceTimer, *s.heightTerrain, s.physicsWorld.world(), s.actorGraph, *s.animationGlobals,
            *s.sessionHost, *s.weapons, s.o.hud.map(), s.playerTest, s.contextWord, *s.playerHudPart});
        // OG-203 (K05): the PlayerTest update callees over the session's owners (the GameObjectManager
        // lists of step 2, the session host's WantedLevelManager / CControlManager / EventManager, the
        // K04 animators, the K20 seats, SaveGame's K41 source).
        s.playerFramePart = std::make_unique<RetailWorldPlayerFrame>(RetailWorldPlayerFrameOwners{
            [&s = s]() { return s.playerTest.get(); },
            [&s = s]() -> RetailGameObjectManagerLists * {
                auto *manager = s.worldLoader->manager();
                return manager ? &manager->lists() : nullptr;
            },
            [&s = s]() -> RetailWantedLevelManager & { return s.sessionHost->wantedInstance(); },
            [&s = s]() { s.sessionHost->processWantedLevel(); },
            [&s = s]() -> RetailControlManager & { return s.sessionHost->controlManager(); },
            [&s = s]() -> RetailEventManager & { return s.sessionHost->events(); },
            s.o.camera,
            [&s = s](const RetailActorAnimationBinding &binding) { return s.playerContextPart->pose(binding); },
            s.o.playerCombat,
            *s.soundPart,
            s.o.random,
            [&s = s]() -> RetailMiniMap * { return &s.o.hud.minimap(); },
            [&s = s](RetailVehicle &vehicle) { return s.npcVehiclesPart.npcVehicle(vehicle); },
            s.npcVehiclesPart,
            s.o.files,
            *s.saveSourcePart}); // K41 (OG-254: the session's RetailWorldSave)
        // OG-355: the attack functions (OG-276) over K18, the K19 attackable world, the K21 sight, the application
        // CameraManager, K11, Lock::s_lock, the K05 frame above, the K17 events and combat Weapons and the K05 combat
        // view.
        s.playerAttackPart = std::make_unique<RetailWorldPlayerAttack>(RetailWorldPlayerAttackOwners{
            *s.characterCombatPart, s.npcCombatPart->attackableWorld(), *s.levelObjectSightPart, s.o.camera,
            [&s = s]() -> RetailWorldHud & { return *s.worldHud; },
            [&s = s]() -> RetailLockInstance & { return *s.lockInstance; }, *s.playerFramePart, *s.npcHostPart,
            [&s = s]() { return s.playerTest.get(); }, s.o.playerCombat, [&s = s]() { return s.weapons.get(); },
            [&s = s](RetailWeapon &weapon) -> RetailWeaponState & { return s.npcHostPart->weaponState(weapon); }});
        // OG-205 (K07): the car interaction's ScriptManager / CControlManager / CameraManager / EventManager
        // callees over the session host, the application CameraManager with the OG-173 Player camera host, the
        // application lrand48 stream; OG-255: the car-interaction words resolve through the Player's object words.
        s.playerScriptPart = std::make_unique<RetailWorldPlayerScript>(RetailWorldPlayerScriptOwners{
            [&s = s]() { return s.playerTest.get(); },
            [&s = s]() { return s.sessionHost->inCinematic(); },
            [&s = s]() { return s.sessionHost->areBlockingCommandsSkipped(); }, // 0x33d03d (as K10)
            [&s = s]() -> RetailControlManager & { return s.sessionHost->controlManager(); },
            [&s = s]() -> RetailEventManager & { return s.sessionHost->events(); },
            s.o.camera,
            [&s = s]() -> RetailPlayerCameraHost & { return s.sessionHost->playerCameraHost(); },
            s.o.random,
            // OG-326: ScriptManager::playerDrives 0x33d141 over the session's ScriptManager (the instance
            // updateScripts runs) and the K29 host (built after this part: resolved per call); justStoleCar's
            // AchievementManager::recordCarStolen 0x345a79 over the K13 state (resolved per call).
            [&s = s]() -> RetailScriptManager * {
                return s.sessionHost ? &s.sessionHost->scriptManagerInstance() : nullptr;
            },
            [&s = s]() -> RetailScriptManagerHost * { return s.scriptManagerHostPart.get(); },
            [&s = s]() -> RetailAchievementState * { return s.achievementStatePart.get(); }});
        // OG-239: the K11 / K13 parts are the session's (hud(), achievements()).
        s.playerHostFacade = std::make_unique<RetailWorldPlayerHost>(
            *s.playerContextPart, *s.playerTargetHost, *s.worldAchievements,
            RetailWorldPlayerParts{*s.playerFramePart, *s.playerVehiclePart, *s.playerScriptPart, *s.playerHudPart,
                                   *s.soundPart});
        s.playerWorld.reset(new RetailPlayerWorld{*s.playerCharacterWorld, s.playerStatics, *s.playerHostFacade, *s.weapons,
                                                  s.contextWord, s.playerPhysicsOwner, s.factionTable});
        const auto type = retailWorldLoadCreatePlayer(s.playerTest, *s.playerWorld, world);
        // The Player's bind is the session's first Character::bindAnimation 0x2f23fd: with s_timelineController it stores
        // Character::s_fistsCombatSequence (0x2f2542..0x2f2560), which Character::punch 0x2f710d and kick read here.
        s.combat.fistsCombatSequence = s.animationGlobals->fistsCombatSequence();
        if (s.levelTables.category[type] != s.playerPhysicsOwner.levelCategory)
            throw std::logic_error("The Player's physics identity is not its LevelObject::s_type category.");
        return type;
    }
    void initWeaponManager() override { weapons().init(); }                         // 0x3312cd
    void setWeaponManagerPlayer() override {                                        // 0x331141
        weapons().setPlayer(static_cast<const RetailCharacter *>(&player()));
    }
    // CHudManager +0x88 != NULL: RetailHud builds its MiniMap(sprite, 5, 6, 7, 22) in its constructor
    // (retail_hud.cpp), so the application's HUD always has one.
    bool hasMinimap() override { return true; }
    // 0x2e026e..0x2e0276: `if (hud->minimap) minimap->followedObject (+0x44) = player`.
    void followPlayerOnMinimap() override { s.followed = &player(); }
    void switchPlayerContext0() override { player().switchContext(0, false); } // 0x301a75

    // ---- K01: step 10
    std::int32_t itemValue88(RetailLevelObject &object) override {
        auto *item = dynamic_cast<RetailItem *>(&object);
        if (!item)
            throw std::logic_error("Category 15 object that is not an Item (Item +88).");
        return item->itemType();
    }
    // MiniMap::registerForMapTracking 0x329679(object, flag): icon = LevelObject +44.
    void registerForMapTracking(RetailLevelObject &object, bool animate) override {
        s.o.hud.minimap().registerForMapTracking(retailMinimapObjectId(object), object.highlightIcon(), animate);
    }
    // WeaponManager::addWeapon 0x3315c5 of the category-4 Weapon.
    void addWeapon(RetailLevelObject &object) override {
        auto *weapon = dynamic_cast<RetailWeaponObject *>(&object);
        if (!weapon)
            throw std::logic_error("Category 4 object that is not a Weapon (WeaponManager::addWeapon).");
        weapons().addWeapon(&weapon->state());
    }

    RetailWeaponManager &weapons() {
        if (!s.weapons)
            throw std::logic_error("WeaponManager call before step 9 built it.");
        return *s.weapons;
    }
    RetailPlayerObject &player() {
        if (!s.playerTest)
            throw std::logic_error("GS3DStuff::playerTest before step 9 (original NULL).");
        return *s.playerTest;
    }
};

// ---------------------------------------------------------------- GSLoading::update callees
// K32 (OG-219): the boundary's RetailWantedHost. The boundary is built before the loader whose
// s_bGameLoaded word the K13 state reads, so the session's RetailWorldWantedHost (over that K13
// part) is built last and every row resolves it at the call.
// OG-694: MissionConditionStayBetween's IEventReceiver on the session's EventManager.
struct RetailWorldSession::StayBetweenEvents final : RetailStayBetweenEvents {
    struct Receiver final : RetailEventReceiver {
        const RetailLevelObject *target; // +8, compared and never read
        std::shared_ptr<bool> attacked;  // +0x14
        Receiver(const RetailLevelObject *object, std::shared_ptr<bool> byte)
            : target(object), attacked(std::move(byte)) {}
        // MissionConditionStayBetween::onEvent 0x337d5c
        void onEvent(const RetailEvent &event, RetailEventManager &) override {
            if (event.eventId() != 16)
                return;
            const auto *npc = dynamic_cast<const RetailAiEvent *>(&event);
            if (!npc)
                throw std::logic_error("MissionConditionStayBetween::onEvent 0x337d5d: an EvNPC (16) without its "
                                       "state (+8) and NPC (+12).");
            if (npc->value() == 9 && npc->subject() == target)
                *attacked = true;
        }
    };
    RetailWorldSession &s;
    // A receiver detached during a dispatch stays in the running group until the next refresh, so it lives until then
    // (the original calls the freed condition there).
    std::vector<std::shared_ptr<void>> detached;
    explicit StayBetweenEvents(RetailWorldSession &session) : s(session) {
        attach = [this](std::string_view target, std::shared_ptr<bool> attacked) {
            return attachReceiver(target, std::move(attacked));
        };
        detach = [this](std::shared_ptr<void> receiver) { detachReceiver(std::move(receiver)); };
    }
    std::shared_ptr<void> attachReceiver(std::string_view target, std::shared_ptr<bool> attacked) {
        auto *manager = s.loader().manager();
        auto *object = manager ? dynamic_cast<RetailLevelObject *>(manager->lists().getGameObjectByName(target, false))
                               : nullptr;
        if (!object)
            throw std::logic_error("MissionConditionStayBetween 0x337eb5: no LevelObject is named \"" +
                                   std::string(target) + "\" (the ctor's LevelObject*).");
        auto &events = s.sessionHost->events();
        if (events.dispatchDepth() == 0)
            detached.clear();
        auto receiver = std::make_shared<Receiver>(object, std::move(attacked));
        events.attach(16, receiver.get());
        return receiver;
    }
    void detachReceiver(std::shared_ptr<void> receiver) {
        auto &events = s.sessionHost->events();
        if (events.dispatchDepth() == 0)
            detached.clear();
        events.detach(16, static_cast<Receiver *>(receiver.get()));
        if (events.dispatchDepth() != 0)
            detached.push_back(std::move(receiver));
    }
};

// OG-693: PlayerTest::Respawn 0x3049e5 of this session. Respawn empties the Player's +192 (0x304a7c vt+0x10
// setVehicle(NULL)) without Vehicle::stopDriving, so the car he died or was arrested in would keep him as its driver.
struct RetailWorldSession::PlayerRespawn final : RetailPlayerRespawn {
    RetailWorldSession &s;
    explicit PlayerRespawn(RetailWorldSession &session) : s(session) {}
    void respawn() override {
        if (auto *player = s.playerTest.get(); player && player->hasVehicleWord())
            retailVehicleReleasePlayer(
                s.playerFramePart->vehicle(player->carState().vehicle, "PlayerTest::Respawn 0x3049e5 (+192)"));
        s.o.playerRespawn.respawn();
    }
};

struct RetailWorldSession::WantedWorld final : RetailWantedHost {
    RetailWorldSession &s;
    explicit WantedWorld(RetailWorldSession &session) : s(session) {}
    RetailWantedHost &host() {
        if (!s.wantedHostObject)
            throw std::logic_error("WantedLevelManager callee before the session's K32 host.");
        return *s.wantedHostObject;
    }
    void raise(std::int32_t id) override { host().raise(id); }
    void attach(std::int32_t id) override { host().attach(id); }
    void detach(std::int32_t id) override { host().detach(id); }
    void meterSetWantedLevel(std::uint32_t level) override { host().meterSetWantedLevel(level); }
    void meterResetTimer() override { host().meterResetTimer(); }
    void meterSetTimer(std::uint32_t timer) override { host().meterSetTimer(timer); }
    bool inCinematic() override { return host().inCinematic(); }
    bool scriptTutorialsArmed() override { return host().scriptTutorialsArmed(); }
    void showWantedTutorial(std::int32_t title, std::int32_t text) override { host().showWantedTutorial(title, text); }
    std::int32_t playerContextWord() override { return host().playerContextWord(); }
    void recordWantedLevel(std::int32_t level) override { host().recordWantedLevel(level); }
    void recordBadgesEscaped(std::int32_t count) override { host().recordBadgesEscaped(count); }
    void copCountMessage(std::int32_t kind, std::int32_t count) override { host().copCountMessage(kind, count); }
};

struct RetailWorldSession::Loading final : RetailLoadingHost {
    RetailWorldSession &s;
    explicit Loading(RetailWorldSession &session) : s(session) {}
    // MenuManager::getInstance 0x2e4895, setText(8, text, NULL) 0x2e51fd. The original passes its
    // sprintf stack buffer (0x2e2c44), which MenuManager keeps as texts[8]; natively the text lives
    // in the session until the next update replaces it.
    void setLoadingText(const std::string &text) override {
        s.loadingTextBuffer = text;
        s.o.menu.setText(8, s.loadingTextBuffer.c_str(), nullptr);
    }
    // Application::GetInstance()->touchScreen (+0x2c), TouchScreenBase::clear 0x34c399.
    void clearTouchScreen() override { s.o.touchScreen.clear(); }
    // OG-249: StateMachine::switchState<GS3DStuff> 0x2e2be9 on the application StateMachine (GSLoading::update
    // passes its own StateMachine argument, the application's Application +0x40): operator new(0x1c) and
    // GS3DStuff() 0x2dc6d9 first, then _switchState 0x2d6649 (GSLoading::dtor 0x2e2c99, ~GSLoading, then
    // GS3DStuff::ctor 0x2dbef9).
    void enterGame() override;
};

// OG-249: GSLoading::ctor / dtor / draw callees over the application's TouchScreenBase, MenuManager and
// RetailLoadingScreen.
struct RetailWorldSession::LoadingCallees final : RetailGSLoadingHost {
    RetailWorldSession &s;
    explicit LoadingCallees(RetailWorldSession &session) : s(session) {}
    void disableTouchScreen() override { s.o.touchScreen.disable(); }
    void enableTouchScreen() override { s.o.touchScreen.enable(); }
    void clearTouchScreen() override { s.o.touchScreen.clear(); }
    void setText(std::int32_t slot, std::int32_t id) override { s.o.menu.setText(slot, id, nullptr); }
    void setText(std::int32_t slot, const char *text) override { s.o.menu.setText(slot, text, nullptr); }
    RetailLoadingScreen &screen() override { return s.o.loadingScreen; }
    void setGameLoaded() override { s.worldLoader->setGameLoaded(true); }
    void loadingUpdate(RetailLoadingState &state) override { state.update(*s.worldLoader, *s.loadingHostObject); }
};

// OG-249: GS3DStuff's callees over the session's parts (no second copy of any owner).
struct RetailWorldSession::GameStateHost final : RetailGS3DStuffHost {
    RetailWorldSession &s;
    explicit GameStateHost(RetailWorldSession &session) : s(session) {}
    // Application +0x38: the session host's EventManager (the one every session part raises on).
    RetailEventManager &events() override { return s.sessionHost->events(); }
    // PlayerTest::GetPlayer 0x300dc9 (s_player, GS3DStuff::playerTest) ->getAmbientSound 0x300e0d.
    std::int32_t playerAmbientSound() override {
        if (!s.playerTest)
            throw std::logic_error("GS3DStuff::ctor 0x2dbef9: PlayerTest::GetPlayer() before step 9 (original NULL).");
        return s.playerTest->getAmbientSound();
    }
    // K12: the session's RetailWorldSound (+0x8c bracket around playEx, looping).
    void playAmbientSound(std::int32_t id) override { s.soundPart->playBracketed(id, true); }
    void showHud() override { s.worldHud->show(); } // K11 CHudManager::show 0x3235b0
    void clearTouchScreen() override { s.o.touchScreen.clear(); }
    std::uint32_t realTime() override { return s.deviceTimer.getRealTime(); }
    void setLastTime(std::uint32_t value) override { s.worldLoader->setLastTime(value); }
    // GS3DStuff::draw 0x2db999: Lock::getInstance 0x2fd1cd (creates s_lock when NULL), then
    // Lock::render 0x2fd291 (OG-347) over the session's RetailLockInstance and device timer.
    void renderLock() override { s.lockInstance->render(); }

    // ---- OG-250: GS3DStuff::update 0x2e078d
    bool doorVehicleSet() override { return static_cast<bool>(s.doorVehicle()); }
    // OG-272: s_vehicle->initializeDriver() 0x30a8bd (GS3DStuff::update 0x2e07ba).
    void initializeDoorVehicleDriver() override { s.gs3dPart->initializeDriver(s.doorVehicle()); }
    void clearDoorVehicle() override { s.playerVehiclePart->clearDoorVehicle(); }
    void updateScenePools(std::int32_t timestamp) override { s.scenePools->update(timestamp); } // 0x321421
    std::uint32_t lastTime() override { return s.worldLoader->lastTime(); }
    // CameraManager::getInstance 0x332539 (s_instance: natively the application RetailCameraManager, which
    // exists from application start) ->getCamera 0x331dd5 `ldr r0, [r0, #8]`: the +8 cameraNode.
    const RetailCameraNode &getCamera() override { return s.o.camera.node; }
    void updateSpawnCenters() override {
        if (!s.spawnSystem)
            throw std::logic_error("SpawnPoint::UpdateSpawnCenters 0x307101 before GameObjectManager::Setup (step 2).");
        s.spawnSystem->updateSpawnCenters();
    }
    RetailGameObjectManager &manager() {
        if (!s.worldLoader->manager())
            throw std::logic_error("GS3DStuff::update 0x2e078d: GS3DStuff::gom is NULL (before GameObjectManager::Setup).");
        return *s.worldLoader->manager();
    }
    RetailGameObjectListEntity *firstObject(std::int32_t list) override { return manager().lists().first(list); }
    // OG-272: GS3DStuff::checkForDespawn(LevelObject*) 0x2dd0c1 (GS3DStuff::update 0x2e0880).
    RetailGameObjectListEntity *checkForDespawn(RetailGameObjectListEntity &object) override {
        return s.gs3dPart->checkForDespawn(&object);
    }
    static RetailLevelObject &levelObject(RetailGameObjectListEntity &object) {
        auto *level = dynamic_cast<RetailLevelObject *>(&object);
        if (!level)
            throw std::logic_error("GS3DStuff::update: a GameObjectManager entry that is not a LevelObject.");
        return *level;
    }
    bool sceneNodeVisible(RetailGameObjectListEntity &object) override {
        // +0x10 && vt+0x48 ISceneNode::isVisible 0x272881 (the hierarchical +0x12c word).
        auto *scene = levelObject(object).sceneNode();
        return scene && scene->root().visible();
    }
    std::int32_t objectType(RetailGameObjectListEntity &object) override {
        return s.levelTables.category[levelObject(object).cachedMetatype()]; // s_type[byte +0x24]
    }
    std::uint32_t objectFlags(RetailGameObjectListEntity &object) override { return levelObject(object).flags(); }
    void clearVehicles() override { s.eligibleVehiclesPart.clear(); }
    void clearPickables() override { s.pickableObjects.clear(); }
    void appendVehicle(RetailGameObjectListEntity &object) override {
        auto *vehicle = dynamic_cast<RetailVehicle *>(&levelObject(object));
        if (!vehicle)
            throw std::logic_error("GS3DStuff::update 0x2e0b5c: an s_type 3 object that is not a Vehicle.");
        s.eligibleVehiclesPart.append(*vehicle);
    }
    void appendPickable(RetailGameObjectListEntity &object) override {
        s.pickableObjects.push_back(levelObject(object).weak_from_this());
    }
    RetailPlayerObject &player() {
        if (!s.playerTest)
            throw std::logic_error("GS3DStuff::update 0x2e078d: GS3DStuff::playerTest is NULL (before step 9).");
        return *s.playerTest;
    }
    void updatePlayer() override { player().update(); } // PlayerTest::Update 0x304ec9
    void stepWorld(std::uint32_t elapsed) override {
        // PhysicAttributes::s_world (read at 0x2e07aa), the K45 vector, Application +0x60 / +0x64.
        RetailWorldUpdate(s.physicsWorld.world(), s.worldStepState).advance(elapsed, s.eligibleVehiclesPart);
    }
    void stopPlayerBody() override {
        auto *physics = player().characterPhysics();
        if (!physics || !physics->actor().body())
            throw std::logic_error("GS3DStuff::update 0x2e09c4: the Player's collisionBody (+180) is NULL.");
        physics->actor().body()->SetLinearVelocity(b2Vec2(0.f, 0.f)); // +0x44 = +0x40 = 0 (no wake)
    }
    std::uint32_t playerMovementFlags() override { return player().flags240(); }
    bool playerHasVehicle() override { return player().getVehicle() != nullptr; } // vt+0xbc 0x301231
    void updatePlayerSceneNode() override { player().updateSceneNode(); }        // 0x302685
    std::size_t vehicleCount() override { return s.eligibleVehiclesPart.size(); }
    void stepVehicle(std::size_t index) override { s.eligibleVehiclesPart.at(index).step(); } // 0x30c035
    std::int32_t playerCarState() override { return player().carState().carState; }        // +372
    // OG-272: GS3DStuff::checkVehicleProximity 0x2dc715 (0x2e0c00) / checkPickableProximity 0x2deba1 (0x2e0a3c)
    // over the eligible vehicle and pickable vectors.
    void checkVehicleProximity() override { s.gs3dPart->checkVehicleProximity(); }
    void checkPickableProximity() override { s.gs3dPart->checkPickableProximity(); }
    // OG-254: ScriptManager::update 0x33f511 over the K29 host (0x2e0a40..0x2e0a46).
    void updateScripts(std::int32_t elapsed) override { s.updateScripts(elapsed); }
    void updateCamera(float elapsed) override { s.o.camera.update(s.sessionHost->playerCameraHost(), elapsed); }
    // OG-254: WantedLevelManager::getInstance()->update(double) 0x342fc9 (0x2e0a62..0x2e0a76) on the session
    // host's manager over the boundary's K32 wanted world.
    void updateWantedLevel(double elapsed) override { s.sessionHost->updateWantedLevel(elapsed); }
    void updateTrails() override {
        auto *trails = s.sessionHost->trailManager();
        if (!trails)
            throw std::logic_error("TrailMgr::Update 0x3490f9: GS3DStuff::s_TrailMgr is NULL (before GS3DStuff::load).");
        trails->update();
    }
    // OG-254: GS3DStuff::updateVisibility 0x2dd7e1 (0x2e0a8e) over the K23 visibilityHost() (OG-200).
    void updateVisibility(std::uint32_t elapsed) override { static_cast<void>(s.updateVisibility(elapsed)); }
    void attachEvent(std::int32_t id, RetailEventReceiver &receiver) override {
        s.sessionHost->events().attach(id, &receiver); // Application +0x38 EventManager::attach 0x354861
    }
};

void RetailWorldSession::Loading::enterGame() {
    if (!s.gsLoading)
        throw std::logic_error("StateMachine::switchState<GS3DStuff> 0x2e2be9 without this session's GSLoading "
                               "on the application StateMachine.");
    if (s.gs3dStuff)
        throw std::logic_error("StateMachine::switchState<GS3DStuff> 0x2e2be9 while a GS3DStuff of this session "
                               "is on the application StateMachine.");
    auto *game = new RetailGS3DStuff(*s.gameStateHost, [session = &s] { session->gs3dStuff = nullptr; });
    s.gs3dStuff = game;
    try {
        s.o.stateMachine._switchState(game);
    } catch (...) {
        // A dtor callback of a state below threw before the push: the machine does not own the
        // new state (an exception of GS3DStuff::ctor leaves it pushed, and owned).
        if (!game->entered())
            delete game;
        throw;
    }
    s.switchedToGame = true;
}

// OG-249 (K42): Shop::trigger's StateMachine::getInstance()->pushState<GS*Menu> (the K27 host's menus).
struct RetailWorldSession::ShopMenus final : RetailWorldKindsMenus {
    RetailApplicationStates &states;
    explicit ShopMenus(RetailApplicationStates &s) : states(s) {}
    void pushCarRentalMenu() override { states.pushCarRentalMenu(); }
    void pushWeaponShopMenu() override { states.pushWeaponShopMenu(); }
    void pushCarRepairMenu() override { states.pushCarRepairMenu(); }
};

// ---------------------------------------------------------------- OG-266: GSFailure / GSBustedMenu callees
// The OG-256 owner table (port/build/reviews/OG-256/notes.md) over the session's parts. The application
// ScriptManager rows go to the bound RetailWorldScriptManagerInstance (bindScriptManager); the Player word
// reads and the WeaponManager rows are the K31 RetailWorldMissionFlowSessionBinding's (a NULL Player or
// WeaponManager throws, as the original dereferences it).
RetailWorldScriptManagerInstance &RetailWorldSession::scriptManager(const char *callee) {
    if (!scriptManagerInstance)
        throw std::logic_error(std::string("unbound host: ") + callee +
                               ": the application's ScriptManager (RetailScriptManager with the K29 / K31 hosts) is "
                               "not bound to this world session (RetailWorldSession::bindScriptManager).");
    return *scriptManagerInstance;
}

struct RetailWorldSession::FailureStateHost final : RetailGSFailureHost {
    RetailWorldSession &s;
    // GSFailure +4: operator new(0x2c), AnimObject() 0x349375 (Reset, +0x24 = 0.5f: RetailAnimObject{}), one per
    // GSFailure; and its +0x28 sprite (getCinematicsHudSprite, the K29 setup +0x20 ASprite).
    std::optional<RetailAnimObject> animation;
    const RetailSprite *animationSprite = nullptr;
    std::vector<RetailGSFailureDraw> draws;
    explicit FailureStateHost(RetailWorldSession &session) : s(session) {}

    RetailAnimObject &anim(const char *callee) {
        if (!animation)
            throw std::logic_error(std::string(callee) + " without GSFailure's +4 AnimObject (the original "
                                                         "dereferences NULL).");
        return *animation;
    }
    // AnimObject +0x28: ASprite::GetAnimDuration / PaintAFrame read it without a NULL test.
    const RetailSprite &sprite(const char *callee) {
        (void)anim(callee);
        if (!animationSprite)
            throw std::logic_error(std::string(callee) + " of GSFailure's AnimObject without its +0x28 sprite.");
        return *animationSprite;
    }
    RetailMission &mission(const char *read) {
        auto *mission = s.sessionHost->mission();
        if (!mission)
            throw std::logic_error(std::string(read) + ": ScriptManager::getMission 0x33d08d is NULL before "
                                                       "loadMissions (the original dereferences it).");
        return *mission;
    }
    // ScriptManager::findScript 0x33d021: `id < +8 ? scripts[id] : NULL`; Script::getState / setState
    // dereference the result.
    RetailScriptVm &script(std::int32_t id, const char *callee) {
        auto *scripts = s.sessionHost->scripts();
        if (!scripts || id < 0 || static_cast<std::size_t>(id) >= scripts->vm().scriptCount())
            throw std::logic_error(std::string(callee) + " of ScriptManager::findScript(" + std::to_string(id) +
                                   ") 0x33d021 = NULL (the original dereferences it).");
        return scripts->vm();
    }
    RetailPlayerObject &player(const char *read) {
        if (!s.playerTest)
            throw std::logic_error(std::string(read) + " before GS3DStuff::load step 9 built the Player "
                                                       "(PlayerTest::GetPlayer 0x300dc9 is NULL).");
        return *s.playerTest;
    }
    RetailGameObjectManager &manager() {
        if (!s.worldLoader->manager())
            throw std::logic_error("GSFailure::update 0x2e2272: GameObjectManager::s_gom is NULL (before Setup).");
        return *s.worldLoader->manager();
    }
    static RetailLevelObject *levelObject(RetailGameObjectListEntity *entity) {
        if (!entity)
            return nullptr;
        auto *level = dynamic_cast<RetailLevelObject *>(entity);
        if (!level)
            throw std::logic_error("GSFailure::update: a GameObjectManager entry that is not a LevelObject.");
        return level;
    }

    void clearTouchScreen() override { s.o.touchScreen.clear(); }
    void hideHud() override { s.worldHud->hide(); }
    void showHud() override { s.worldHud->show(); }
    void pauseScripts() override { s.scriptManager("ScriptManager::pause 0x33d105").pause(); }
    void resumeScripts() override { s.scriptManager("ScriptManager::resume 0x33cffd").resume(); }
    void createAnimation() override {
        if (animation)
            throw std::logic_error("GSFailure::ctor 0x2e1ff4: a second AnimObject while this host's is live.");
        animation.emplace();
        animationSprite = nullptr;
    }
    void setAnimationSprite() override {
        (void)anim("AnimObject +0x28 store (GSFailure::ctor 0x2e1ffe)");
        animationSprite = &s.scriptManager("ScriptManager::getCinematicsHudSprite 0x33d0a5").cinematicsHudSprite();
    }
    // AnimObject::SetPosition 0x3493c1: +4 / +8 / +0xc.
    void setAnimationPosition(float x, float y, float z) override {
        auto &a = anim("AnimObject::SetPosition 0x3493c1");
        a.x = x;
        a.y = y;
        a.z = z;
    }
    // AnimObject::SetAnim(int, int) 0x349401: SetAnim(int) 0x3493d9, then +0x18 = flags.
    void setAnimation(std::int32_t id, std::int32_t flags) override {
        auto &a = anim("AnimObject::SetAnim(int, int) 0x349401");
        a.setAnim(id);
        a.frameLimit = flags;
    }
    bool animationOver() override {
        return retailScriptManagerAnimationOver(anim("AnimObject::IsAnimOver 0x349445"),
                                                sprite("AnimObject::IsAnimOver 0x349445"), "GSFailure +4");
    }
    // AnimObject vt+0 Update 0x349639 = UpdateFrame 0x3495b1 (the int argument is unread).
    void updateAnimation(std::int32_t) override {
        anim("AnimObject::Update 0x349639").update(sprite("AnimObject::Update 0x349639"));
    }
    void drawAnimation() override {
        RetailGSFailureDraw draw;
        draw.op = RetailGSFailureDraw::Op::animation;
        anim("AnimObject::Draw 0x34950d").draw(sprite("AnimObject::Draw 0x34950d"), draw.commands);
        draws.push_back(std::move(draw));
    }
    // ~AnimObject 0x3493a1 and operator delete (GSFailure::dtor; +4 keeps its value, only ~GSFailure follows).
    void deleteAnimation() override {
        (void)anim("~AnimObject 0x3493a1");
        animation.reset();
        animationSprite = nullptr;
    }
    void setCameraTouchScreenInputs(bool enabled) override { s.o.camera.setTouchScreenInputs(enabled); }
    // enterMode(2, GetPlayer()->getVehicle() (vt+0x1c), 0.0f, 0): the vehicle of the Player's seat (K20).
    void cameraFollowVehicle() override {
        auto &host = s.sessionHost->playerCameraHost();
        const auto seat = player("PlayerTest::getVehicle 0x301231 (GSFailure::update)").getVehicle();
        const RetailCameraObject target = seat ? host.identity(s.npcVehiclesPart.vehicle(*seat)) : retailCameraNull;
        s.o.camera.enterMode(host, 2, target, 0.0f, 0);
    }
    // enterMode(0, GetPlayer() ? GetPlayer() + 4 : NULL, 0.0f, 0).
    void cameraFollowPlayer() override {
        auto &host = s.sessionHost->playerCameraHost();
        s.o.camera.enterMode(host, 0, s.playerTest ? host.identity(*s.playerTest) : retailCameraNull, 0.0f, 0);
    }
    std::int32_t missionState() override { return mission("Mission::getState 0x335c99 (GSFailure::ctor)").getState(); }
    // ScriptManager::missionIdle 0x33d2e1 / missionFail 0x33e8ad: `if (mission) mission->idle() / fail()`.
    void missionIdle() override {
        if (auto *m = s.sessionHost->mission())
            m->idle(*s.missionHostObject);
    }
    void missionFail() override {
        if (auto *m = s.sessionHost->mission())
            m->fail(*s.missionHostObject);
    }
    std::int32_t missionFailureCause() override {
        return mission("Mission::failureCause 0x335c9d (GSFailure::draw2d)").failureCause();
    }
    std::int32_t failureCause() override {
        return s.scriptManager("ScriptManager::getFailureCause 0x33d091").failureCause();
    }
    bool screenPressed() override { return s.missionHostObject->screenPressed(); } // checkScreenPress 0x33f4c9 (K30)
    std::int32_t scriptState(std::int32_t id) override {
        return static_cast<std::int32_t>(script(id, "Script::getState 0x3390e1").state(static_cast<std::uint32_t>(id)));
    }
    void startScript(std::int32_t id) override {
        // setState(State2) reads the player context through the VM's host. GSFailure::update runs outside
        // ScriptManager::update, which binds the K33 facade only for its own pass, so it is bound for this call.
        auto &vm = script(id, "Script::setState 0x33922d");
        struct Rebind {
            RetailScriptVm &vm;
            RetailScriptHost *previous;
            ~Rebind() { vm.bind(previous); }
        } rebind{vm, vm.boundHost()};
        vm.bind(&s.scriptHost());
        vm.setState(static_cast<std::uint32_t>(id), RetailScriptVm::State::running, RetailScriptVm::anyContext);
    }
    void respawnFromBustedOrDie(bool busted) override {
        s.scriptManager("ScriptManager::respawnFromBustedOrDie 0x33e7ed").respawnFromBustedOrDie(busted);
    }
    RetailFailureCutsceneStatics &cutscenes() override { return s.o.failureCutscenes; }
    void beginCutsceneSound() override { s.o.audio.beginCutscene(); } // SoundManager::beginCutscene 0x3533b9
    void endCutsceneSound() override { s.o.audio.endCutscene(); }     // SoundManager::endCutscene 0x352a55
    void stopSound(std::int32_t id, std::int32_t channel, std::int32_t fadeMs) override {
        s.soundPart->stop(id, channel, fadeMs);
    }
    // SoundManager::playPriorityAudio 0x3537cd: beginCutscene, then playEx(id, NULL, loop, ...).
    void playPriorityAudio(std::int32_t id, bool loop) override { s.o.audio.playPriority(static_cast<unsigned>(id), loop); }
    bool playerDead() override { return player("Character::isDead 0x2f1f1d (GSFailure)").isDead(); }
    bool playerArrested() override { return s.missionFlowSessionPart->playerUnknown424(); }
    std::uint32_t playerFlags240() override { return s.missionFlowSessionPart->playerFlags240(); }
    bool playerHasVehicle() override {
        return player("PlayerTest::getVehicle 0x301231 (GSFailure::update)").getVehicle() != nullptr;
    }
    void respawnPlayer() override { s.playerRespawnPart->respawn(); } // PlayerTest::Respawn 0x3049e5 (K04)
    void stopPlayer() override { player("PlayerTest::Stop 0x301a3d (GSFailure::dtor)").stop(); }
    // CHudManager +0x88 MiniMap (the application RetailHud always builds it): +0x44 = GetPlayer() ? GetPlayer()
    // + 4 : NULL.
    void minimapFollowPlayer() override { s.setMinimapFollowed(s.playerTest.get()); }
    void unlockControls() override { s.sessionHost->controlManager().unlock(); } // CControlManager::unlock 0x32d445
    void recordNbArrests() override { s.achievementStatePart->recordNbArrests(); }
    bool achievementCompleted(std::int32_t id) override {
        return s.achievementStatePart->completed(static_cast<std::size_t>(id)); // IsAchievementCompleted 0x344ed5
    }
    RetailLevelObject *firstGameObject() override { return levelObject(manager().lists().first(0)); } // GetFirst(0)
    RetailLevelObject *nextGameObject(RetailLevelObject &object) override { return levelObject(object.next()); } // +0xc
    std::uint32_t gameObjectFlags(RetailLevelObject &object) override { return object.flags(); }               // +4
    // GameObjectManager::despawn 0x316579 (the GS3DStuff::forceDespawn body, world_host_npc.h); the next object
    // it returns is unread.
    void despawn(RetailLevelObject &object) override {
        (void)retailGameObjectDespawn(object, RetailDespawnOwners{*s.lockInstance, s.sessionHost->events(), s.levelTables,
                                                                  manager().lists(), s.spawnSystem.get()});
    }
    std::array<std::int32_t, 2> screenDimensions() override {
        if (!s.o.mission.screenDimensions)
            throw std::logic_error("Application::GetScreenDimensions 0x2d483d without the application's screen size.");
        return s.o.mission.screenDimensions();
    }
    // Application +0x24 device vt+0x18 getVideoDriver: the read of the driver the next draw is issued on (no
    // state of its own); the draws are recorded for the renderer (takeFailureDraws).
    void bindVideoDriver() override {}
    void drawRectangle(std::uint32_t color, std::int32_t width, std::int32_t height) override {
        RetailGSFailureDraw draw;
        draw.op = RetailGSFailureDraw::Op::rectangle;
        draw.color = color;
        draw.width = width;
        draw.height = height;
        draws.push_back(std::move(draw));
    }
    void setText(std::int32_t slot, std::int32_t id) override { (void)s.o.menu.setText(slot, id, nullptr); }
    void popApplicationState() override { s.o.stateMachine.popState(); } // StateMachine::getInstance ->popState
};

struct RetailWorldSession::BustedMenuStateHost final : RetailGSBustedMenuMenuManagerHost {
    RetailWorldSession &s;
    explicit BustedMenuStateHost(RetailWorldSession &session) : s(session) {}
    void clearTouchScreen() override { s.o.touchScreen.clear(); }
    void pauseScripts() override { s.scriptManager("ScriptManager::pause 0x33d105").pause(); }
    void resumeScripts() override { s.scriptManager("ScriptManager::resume 0x33cffd").resume(); }
    void hideHud() override { s.worldHud->hide(); }
    void showHud() override { s.worldHud->show(); }
    std::int32_t keepWeaponsWhenBustedCost() override { return s.missionFlowSessionPart->keepWeaponsWhenBustedCost(); }
    void lockAllWeapons() override { s.missionFlowSessionPart->lockAllWeapons(); }
    void playSound(std::int32_t id) override { (void)s.soundPart->playBracketed(id, false); } // +0x8c bracket, playEx
    void subPlayerCash(std::int32_t amount) override { retailWorldPlayerSubCash(*s.missionFlowSessionPart, amount); }
    void clearPlayerContextArmor() override { s.missionFlowSessionPart->playerContextArmor() = 0; }
    void popApplicationState() override { s.o.stateMachine.popState(); }

  protected:
    // OG-596: the six MenuManager callees (getDepth 0x2e465d, hideTexts 0x2e4185 / showTexts 0x2e4161, the "CopBribe"
    // getState 0x2e4229 + Menus::Dialog::SetMessage 0x2e75dd / Menus::ConfirmPayment::SetPrice 0x2e8529, push 0x2e64bd,
    // Menus::Confirm::Confirmed 0x2e7385) are RetailGSBustedMenuMenuManagerHost's (OG-562) over the application
    // MenuManager and its +0xbc MenuFX, the same calls CityRender's CityBustedMenuHost makes.
    RetailMenuManager &bribeMenuManager(const char *) override { return s.o.menu; }
};

// OG-351: the GSBlockingTutorial callees (retail_gs_blocking_tutorial.h) over the session's owners.
struct RetailWorldSession::BlockingTutorialStateHost final : RetailGSBlockingTutorialHost {
    RetailWorldSession &s;
    explicit BlockingTutorialStateHost(RetailWorldSession &session) : s(session) {}
    void clearTouchScreen() override { s.o.touchScreen.clear(); } // Application +0x2c TouchScreenBase::clear
    void pauseScripts() override { s.scriptManager("ScriptManager::pause 0x33d105").pause(); }
    void resumeScripts() override { s.scriptManager("ScriptManager::resume 0x33cffd").resume(); }
    void lockHud() override { s.worldHud->lock(); }     // Application +0x4c CHudManager::lock 0x3235e5
    void unlockHud() override { s.worldHud->unlock(); } // CHudManager::unlock 0x3235ed
    void popAllMenus(bool silent) override { s.o.menu.popAll(silent); } // MenuManager::popAll 0x2e6461
    std::int32_t menuDepth() override { return s.o.menu.getDepth(); }  // MenuManager::getDepth 0x2e465d
    void hideMenuTexts() override { retailMenuHideTexts(s.o.menu); }    // MenuManager::hideTexts 0x2e4185
    void showMenuTexts() override { retailMenuShowTexts(s.o.menu); }    // MenuManager::showTexts 0x2e4161
    void pushMenu(const char *name, bool silent) override { s.o.menu.push(name, silent); } // MenuManager::push 0x2e64bd
    void popApplicationState() override { s.o.stateMachine.popState(); } // StateMachine::getInstance ->popState
};

const RetailAnimObject *RetailWorldSession::failureAnimation() const {
    return failureStateHost->animation ? &*failureStateHost->animation : nullptr;
}

RetailGSFailureHost &RetailWorldSession::failureHost() { return *failureStateHost; }

std::vector<RetailGSFailureDraw> RetailWorldSession::takeFailureDraws() { return std::exchange(failureStateHost->draws, {}); }

RetailVirtualTimer &RetailWorldSession::virtualTimer() {
    // OG-367: os::Timer's statics belong to the device (CIrrDeviceStub's initTimer 0x1e095c), not to a world session.
    if (!o.virtualTimer)
        throw std::logic_error("irr::os::Timer (CIrrDeviceStub::CIrrDeviceStub's initTimer 0x1e095c): the session's owners "
                               "passed no device virtual timer (RetailWorldSessionOwners::virtualTimer).");
    return *o.virtualTimer;
}

// ---------------------------------------------------------------- the session
RetailWorldSession::RetailWorldSession(const RetailWorldSessionOwners &owners) : o(owners) {
    scenePools = std::make_unique<RetailScenePoolManager>(actorGraph, deviceTimer);
    // OG-389: the session's CResFileManager stand-in first; every animation-library consumer asks it.
    animators = std::make_unique<RetailColladaAnimatorDatabase>(o.files);
    // Character's anim_ingame catalogue and full library (WORLD_LOAD.md "Ownership" 2): the database's decode.
    animationGlobals = std::make_unique<RetailActorAnimationGlobals>(*animators);
    character.animation = animationGlobals.get(); // s_timelineController stays NULL until step 9
    character.materialTypes = npc.materialTypes = playerStatics.materialTypes = &materialTypeTable;
    // OG-274 (K23): Character +196 / PlayerTest +372 over the NPC's K20 view and the Player.
    contactCharactersPart = std::make_unique<RetailWorldContactCharacters>(RetailWorldContactCharacterOwners{
        [this]() -> RetailGameObjectManagerLists * {
            auto *m = worldLoader ? worldLoader->manager() : nullptr;
            return m ? &m->lists() : nullptr;
        },
        [this]() { return playerTest.get(); }, npcVehiclesPart}); // OG-280: the session's K20 seat views
    // OG-200 (K23): the listener's game bindings over the session's objects (resolved per call).
    contactHostPart = std::make_unique<RetailWorldContactHost>(RetailWorldContactOwners{
        [this]() -> RetailGameObjectManagerLists * {
            auto *m = worldLoader ? worldLoader->manager() : nullptr;
            return m ? &m->lists() : nullptr;
        }, [this]() { return spawnSystem.get(); },
        [this]() { return playerTest.get(); }, playerPhysicsOwner,
        [this]() -> RetailPlayerObjectHost * { return playerHostFacade.get(); },
        [this]() -> RetailControlManager & {
            if (!sessionHost)
                throw std::logic_error("CControlManager::lock 0x32d1bd before the session host exists.");
            return sessionHost->controlManager();
        },
        [this]() -> RetailEventManager & {
            if (!sessionHost)
                throw std::logic_error("EventManager::raise 0x35494d before the session host exists.");
            return sessionHost->events();
        },
        [this]() -> RetailWorldSound & { return *soundPart; }, o.random, npcVehiclesPart, *contactCharactersPart});
    listener = std::make_unique<RetailContactListener>(*contactHostPart);
    // OG-274: s_explosion is the K15 part's scene; m_bloodSplash is the session's K18 RetailWorldCharacterCombat
    // (OG-280; built below, resolved per call: NULL before it exists throws naming it).
    visibilityNodesPart = std::make_unique<RetailWorldVisibilityNodes>(RetailWorldVisibilityPartOwners{
        [this]() { return explosionHostPart.get(); }, [this]() { return characterCombatPart.get(); }});
    visibilityHostPart = std::make_unique<RetailWorldVisibilityHost>(RetailWorldVisibilityOwners{
        [this]() -> const RetailVisibilityWorld * { return visibility.get(); },
        [this]() -> const RetailBatchCityStream * { return batches.get(); }, [this]() { return spawnSystem.get(); },
        [this]() -> RetailGameObjectManagerLists * {
            auto *m = worldLoader ? worldLoader->manager() : nullptr;
            return m ? &m->lists() : nullptr;
        }, [this]() { return playerTest.get(); },
        [this]() { return boundaryHost.get(); }, [this]() -> RetailLockInstance & { return *lockInstance; },
        explosion, combat, *visibilityNodesPart, [this]() { return collisionBodiesPart.get(); }});
    // OG-196: the jump-surface branch's owner->+24->SetCurrentJumpShape: a Vehicle's PhysicAttributes
    // are the K45 part's (resolved per call); any other owner is the K23 host's (OG-274, which names it).
    filter = std::make_unique<RetailContactFilter>(
        [this]() -> const RetailPhysicsOwnerState * { return playerTest ? &playerPhysicsOwner : nullptr; },
        [this](RetailPhysicsOwnerState &owner, b2Shape &surface) {
            if (vehicleAttributesPart && vehicleAttributesPart->setCurrentJumpShape(owner, surface))
                return;
            contactHostPart->setCurrentJumpShape(owner, surface);
        });
    vehicleBindings = std::make_unique<RetailVehicleSceneBindings>(*animators);
    cGameFactory = std::make_unique<RetailColladaSceneFactory>(o.files, *animators,
                                                               RetailColladaSceneFactory::Kind::gameFactory);
    cCarFactory = std::make_unique<RetailColladaSceneFactory>(o.files, *animators,
                                                              RetailColladaSceneFactory::Kind::carFactory,
                                                              vehicleBindings.get());
    // OG-199 (K12): SoundManager over the application's RetailAudio. CHudManager::hide / show (K11), the
    // ScriptManager's isInCinematic and Vehicle::UpdateCarSounds (K08) of its radio host are this
    // session's parts, resolved per call.
    soundPart = std::make_unique<RetailWorldSound>(RetailWorldSoundOwners{
        o.audio,
        [this]() -> RetailWorldHud & {
            if (!worldHud)
                throw std::logic_error("CHudManager (K11) call of the K12 radio host before the session's HUD.");
            return *worldHud;
        },
        [this]() {
            if (!sessionHost)
                throw std::logic_error("ScriptManager::isInCinematic 0x33d04d (K12 radio host) before the session host.");
            return sessionHost->inCinematic();
        },
        [this]() -> RetailWorldVehicleScene & {
            if (!vehicleScenePart)
                throw std::logic_error("Vehicle::UpdateCarSounds 0x30822d (K12 radio host) before the K08 part.");
            return *vehicleScenePart;
        }});
    // OG-210 (K14): Weapon.cpp / WeaponManager.cpp's callees over the session's owners. The parts built
    // later (K11 hud, K13 achievements, the step-9 Player and its K03 targets, the step-12
    // BulletTraceManager) are resolved at each call.
    const RetailWorldWeaponOwners weaponOwners{
        o.files, actorGraph, *animators, *cGameFactory, deviceTimer, levelTables, *soundPart, o.playerCombat,
        [this]() -> RetailWorldHud & {
            if (!worldHud)
                throw std::logic_error("CHudManager (K11) call of a K14 host before the session's HUD.");
            return *worldHud;
        },
        [this]() -> RetailWorldAchievements & {
            if (!worldAchievements)
                throw std::logic_error("AchievementManager (K13) call of a K14 host before the session's achievements.");
            return *worldAchievements;
        },
        // GS3DStuff::s_bulletManager: the session host's own BulletTraceManager (non-const object).
        [this]() { return const_cast<RetailBulletTraceManager *>(sessionHost ? sessionHost->bulletManager() : nullptr); },
        [this]() { return playerTest.get(); },
        [this]() -> RetailPlayerTargetHost * { return playerTargetHost.get(); },
        [this]() { return weapons.get(); }};
    weaponHostPart = std::make_unique<RetailWorldWeaponHost>(weaponOwners);
    weaponManagerHostPart = std::make_unique<RetailWorldWeaponManagerHost>(weaponOwners);
    playerWeaponHostPart = std::make_unique<RetailWorldPlayerWeaponHost>(weaponOwners);
    // OG-212 (K16): Rocket.cpp's callees over the K14 weapon host, the physics world, the height terrain
    // (LoadArrays, step 6) and the Player (step 9), both resolved per call, and the K12 sound.
    rocketHostPart = std::make_unique<RetailWorldRocketHost>(RetailWorldRocketOwners{
        *weaponHostPart, physicsWorld.world(), levelTables, *soundPart, [this] { return heightTerrain.get(); },
        [this] { return playerTest.get(); }});
    // OG-195 (K27): the kind objects' callees over the application's CameraManager, CHudManager MiniMap,
    // MenuManager and tutorial owner, and (per call) the session's ScriptManager / Mission / WantedLevelManager /
    // Player / K13 part; Item::s_billboardFactory over the DefaultFactory animator database.
    // ---- OG-280: the K08 facade and the K17..K20 actor parts, built before the canonical creators, the K03
    // level targets and the Player that borrow them. Each owner a later step builds is resolved at the call.
    vehicleHostPart = std::make_unique<VehicleHost>(*this);
    // K18 (OG-206): the Character combat world over GetPlayer, s_type, the session host's EventManager /
    // CControlManager, SceneNodeManager, the root, the device timer, Lock::s_lock, Factions, the application
    // CameraManager and lrand48 stream, the K21 AI owner, the K12 sound, the K11 HUD and the K20 seats.
    characterCombatPart = std::make_unique<RetailWorldCharacterCombat>(RetailWorldCharacterCombatOwners{
        [this]() { return playerTest.get(); }, [this]() -> RetailLevelObjectTables & { return levelTables; },
        [this]() -> RetailEventManager & {
            if (!sessionHost)
                throw std::logic_error("EventManager (Application +0x38) of a K18 combat row before the session host.");
            return sessionHost->events();
        },
        [this]() -> RetailScenePoolManager & { return *scenePools; }, [this]() -> RetailActorGraph & { return actorGraph; },
        [this]() -> RetailScenePoolTimer & { return deviceTimer; },
        [this]() -> RetailLockInstance & { return *lockInstance; },
        [this]() -> const RetailFactions & { return factionTable; }, [this]() -> RetailCameraManager & { return o.camera; },
        [this]() -> RetailControlManager & {
            if (!sessionHost)
                throw std::logic_error("CControlManager (Application +0x48) of a K18 combat row before the session host.");
            return sessionHost->controlManager();
        },
        [this]() -> RetailWorldAi & { return o.ai; }, [this]() -> RetailWorldSound & { return *soundPart; },
        [this]() -> RetailWorldHud & {
            if (!worldHud)
                throw std::logic_error("CHudManager (K11) call of a K18 combat row before the session's HUD.");
            return *worldHud;
        },
        o.random, npcVehiclesPart});
    // K19 (OG-207): the NPC combat world over the GameObjectManager lists (step 2), the WeaponManager (step 9)
    // and the K14 constructSecondary scenes; its bindings' combatWeapon is the K17 host's weaponState.
    npcCombatPart = std::make_unique<RetailWorldNpcCombat>(
        *characterCombatPart,
        RetailWorldNpcCombatOwners{[this]() -> RetailGameObjectManagerLists * {
                                       auto *manager = worldLoader ? worldLoader->manager() : nullptr;
                                       return manager ? &manager->lists() : nullptr;
                                   },
                                   [this]() { return weapons.get(); },
                                   [this](void *identity) { return weaponHostPart->constructedScene(identity); },
                                   // OG-363: CameraManager::getCamera 0x331dd5 ->getViewFrustum (vt+0x150).
                                   [this]() { return viewFrustum("LevelObject::isVisibleOnScreen 0x31696d"); }});
    // OG-350: the Character vehicle transitions' owners: K18 (built above), the K17 host and the K20 seat part
    // (built below, resolved per call), the K07 player script (GS3DStuff::load, resolved per call). Character::show
    // 0x2f4659 is RetailCharacter::show (OG-349).
    npcCombatBindingsPart = std::make_unique<RetailWorldNpcCombatBindings>(RetailWorldNpcCombatBindingOwners{
        [this](RetailWeapon &weapon) -> RetailWeaponState & { return npcHostPart->weaponState(weapon); },
        npcVehiclesPart, [this]() -> RetailWorldCharacterCombat & { return *characterCombatPart; },
        [this]() -> RetailNpcHost & { return *npcHostPart; }, [this]() -> RetailCharacterHost & { return *npcHostPart; },
        [this]() -> RetailNpcSeatPart & { return *npcSeatPart; },
        [this](bool left) {
            if (!playerScriptPart)
                throw std::logic_error("Character::positionInVehicle 0x2f4a79 on the Player before GS3DStuff::load "
                                       "built the K07 player script part.");
            playerScriptPart->positionInVehicle(left);
        }});
    // K17 (OG-194): the NPC / Character host over this session (RetailWorldSessionNpcView, the application
    // CHudManager MiniMap and lrand48 stream), the application K21 AI owner (AIManager::getInstance resolved
    // per call), the K19 parts above, the K20 seat part, the K29 taggedKilled part, the K12 sound and the K13
    // achievements (built after the loader, resolved per call).
    npcSeatPart = std::make_unique<NpcSeatPart>(*this);
    npcScriptPart = std::make_unique<NpcScriptPart>(*this);
    npcSessionView = std::make_unique<RetailWorldSessionNpcView>([this]() { return this; }, &o.hud.minimap(), o.random);
    npcHostPart = std::make_unique<RetailWorldNpcHost>(
        *npcSessionView,
        RetailWorldNpcParts{[this]() -> RetailAiManager & { return o.ai.manager(); }, o.ai.globals(), o.ai.combatSfx(),
                            o.ai.detect(), o.ai, *npcCombatBindingsPart, *npcCombatPart, *npcSeatPart, *npcScriptPart,
                            *soundPart, [this]() -> RetailWorldAchievements & {
                                if (!worldAchievements)
                                    throw std::logic_error("AchievementManager (K13) call of the K17 host before the "
                                                           "session's achievements.");
                                return *worldAchievements;
                            }});
    shopMenus = std::make_unique<ShopMenus>(appStates); // OG-249: K42 over the application StateMachine
    // OG-280b: MenuManager::setTutorialIds over the application MenuManager (K38 / K42) and the K30 Mission's K33
    // condition targets (resolved per call).
    // OG-351: pushState<GSBlockingTutorial> on the application StateMachine over the session's state host.
    blockingTutorialStateHost = std::make_unique<BlockingTutorialStateHost>(*this);
    tutorialPart = std::make_unique<RetailWorldSessionTutorial>(o.menu, o.stateMachine, *blockingTutorialStateHost);
    missionTargetsPart = std::make_unique<RetailWorldSessionMissionTargets>(*this);
    kindsSessionPart =
        std::make_unique<RetailWorldKindsSessionBinding>([this]() -> RetailWorldSession & { return *this; });
    kindsHostPart = std::make_unique<RetailWorldKindsHost>(RetailWorldKindsOwners{
        *kindsSessionPart, o.files, *animators, levelTables, *scenePools, o.camera, o.hud.minimap(), o.menu, *tutorialPart, npcVehiclesPart,
        *shopMenus});
    // CustomBillboardSceneNode::OnAnimate 0x2f800d: CameraManager::getInstance()->getCamera(), its getAbsolutePosition
    // (vt+0xb8, as its last OnAnimate stored it) and getTarget (vt+0x11c). The Items' glows and the Lock's arrow.
    const auto billboardCamera = [this] {
        const auto &absolute = boundary().cameraAbsolute();
        if (!absolute)
            throw std::logic_error("CustomBillboardSceneNode::OnAnimate 0x2f800d of a visible billboard before load step 5 "
                                   "added the CameraManager's camera.");
        const auto &at = *absolute;
        const auto &target = o.camera.node.target;
        return RetailActorBillboardCamera{{at[12], at[13], at[14]}, {target[0], target[1], target[2]}};
    };
    kindsHostPart->billboardFactory().setCamera(billboardCamera);
    // OG-336: every created Vehicle's vt+0x78 Vehicle::disable 0x310fa9 callees (the session, K21, K20 seats).
    vehicleDisablePart = makeRetailWorldSessionVehicleDisable(*this, o.ai, npcVehiclesPart);
    canonicalCreators = std::make_unique<RetailCanonicalGameObjectFactory>(RetailCanonicalCreatorOwners{
        physicsWorld.world(), *vehicleHostPart, *cCarFactory, *cGameFactory,
        RetailNpcCreatorOwners{character, *npcHostPart, o.random, weaponAmmo, o.reloadSound, npc, *npcHostPart}, kinds,
        *kindsHostPart, *weaponHostPart, explosion, o.explosionHost, *rocketHostPart, &materialTypeTable,
        vehicleDisablePart.get()});
    // Lock::s_lock: the one RetailLockInstance of this world (its Lock is NULL until the first
    // getInstance 0x2fd1cd), shared by every Lock consumer (lock()).
    lockInstance = std::make_unique<RetailLockInstance>(RetailLockWorld{o.files, *animators, actorGraph, deviceTimer, levelTables});
    lockInstance->setBillboardCamera(billboardCamera);
    // OG-239 (K03): GetPlayer()'s target (the K17 facade's player()) and Lock::getInstance for the
    // level objects; the Explosion Lock rows.
    // OG-282: the device graph (nested highlight edges) and LevelObject::s_highlights, which the
    // RetailSessionHost built below loads (GS3DStuff::load step 11).
    levelTargetHost = std::make_unique<RetailWorldLevelObjectTargets>(
        *npcHostPart, *lockInstance, actorGraph,
        [this]() -> const RetailLevelObjectHighlights * { return sessionHost ? &sessionHost->highlights() : nullptr; });
    lockExplosionHost = std::make_unique<RetailLockExplosionTargets>(*lockInstance);
    // OG-211 (K15): the Explosion callees over s_world, s_type, the root, the DefaultFactory animator database,
    // the K03 Lock rows and (per call) the GameObjectManager lists (after step 2), GetPlayer (after step 9) and
    // the SpawnPoint pool (after step 2).
    explosionHostPart = std::make_unique<RetailWorldExplosion>(RetailWorldExplosionOwners{
        o.files, *animators, actorGraph, physicsWorld, levelTables, *lockExplosionHost,
        [this]() -> RetailGameObjectManagerLists * {
            auto *manager = worldLoader ? worldLoader->manager() : nullptr;
            return manager ? &manager->lists() : nullptr;
        },
        [this]() { return playerTest.get(); },
        // OG-211 review: SpawnPoint::s_spawnPool (bound after step 2).
        [this]() { return spawnSystem ? &spawnSystem->spawnPool() : nullptr; }});
    // OG-239 (K11): CHudManager. CDrivingHud::show's Player read is GS3DStuff::playerTest and, for its
    // vehicle metatype, the step-9 Player host (built after this HUD, read only with a Player).
    hudPlayer = std::make_unique<RetailWorldHudSessionPlayer>(playerTest, [this]() -> RetailPlayerHost & {
        if (!playerHostFacade)
            throw std::logic_error("CDrivingHud::show's LevelObject::GetMetatype before the step-9 Player host.");
        return *playerHostFacade;
    });
    worldHud = std::make_unique<RetailWorldHud>(o.hud, o.hudInCutscene, *hudPlayer, o.hudControls);
    // OG-141: the HUD touch components' Application +0x2c TouchScreenBase, +0x38 EventManager (the step-13 session
    // host's, resolved per raise) and SoundManager.
    hudInput.input = std::make_unique<RetailWorldHudInput>(
        o.touchScreen,
        [this]() -> RetailEventManager & {
            if (!sessionHost)
                throw std::logic_error("EventManager::raise 0x35494d (EvVirtualButton) before the step-13 session host.");
            return sessionHost->events();
        },
        o.audio);
    // OG-407: Cash::drawCash 0x327a71's StringManager::formatAmount 0x34b3c5 is Application +0x44's.
    hudInput.input->bindStrings(o.strings);
    o.hud.bindInput(hudInput.input.get());
    hudInput.hud = &o.hud;
    // OG-141b: CHudManager::update 0x324399's driving-HUD menu rule reads the application MenuManager.
    hudInput.menu = std::make_unique<RetailWorldHudMenuBinding>(o.menu);
    worldHud->bindMenu(hudInput.menu.get());
    playerHudPart = std::make_unique<RetailWorldPlayerHud>(*worldHud);
    // OG-239 (K09): Application +0x38 EventManager and GS3DStuff::s_TrailMgr are the session host's,
    // GetPlayer the step-9 slot, the device clock this session's.
    // OG-196 (K45): PhysicAttributes::s_world and the step-6 terrain context (s_heightmap / s_PoolID).
    vehicleAttributesPart = std::make_unique<RetailWorldVehicleAttributes>(
        RetailWorldVehicleAttributesOwners{[this]() { return heightTerrain.get(); }, physicsWorld.world()});
    vehiclePhysicsPart = std::make_unique<RetailWorldVehiclePhysics>(RetailWorldVehiclePhysicsOwners{
        o.ai, o.ai.world(), npcVehiclesPart, *vehicleAttributesPart,
        [this]() -> RetailEventManager & { return sessionHost->events(); },
        [this]() { return sessionHost->trailManager(); }, o.random, [this]() { return playerTest.get(); },
        [this]() -> RetailScenePoolTimer & { return deviceTimer; }, *contactCharactersPart});
    // OG-193 (K08): the OG-169 bindings, the CCarFactory constructions, CGameFactory, the root, the
    // anim_ingame globals, the session host's EventManager, GetPlayer, the video driver's textures and
    // the CHudManager MiniMap.
    vehicleScenePart = std::make_unique<RetailWorldVehicleScene>(RetailWorldVehicleSceneOwners{
        [this]() -> RetailVehicleSceneBindings & { return *vehicleBindings; },
        [this](RetailActorScene &scene) { return cCarFactory->owner(scene); },
        [this]() -> RetailScenePoolFactory & { return *cGameFactory; }, [this]() -> RetailActorGraph & { return actorGraph; },
        [this]() -> RetailActorAnimationGlobals & { return *animationGlobals; },
        [this]() -> RetailEventManager & { return sessionHost->events(); }, [this]() { return playerTest.get(); },
        o.driver.textures, &o.hud.minimap(), *soundPart, o.vehicleTextureFiltering});
    // OG-198 (K10): GetPlayer, the K13 AchievementManager state (built after the loader), the session
    // host's EventManager and ScriptManager, the Explosion statics, the application Randomizer, the K15
    // explosion host and the K21 owner (its AI world rows and LevelObject sight dependency).
    vehicleWorldPart = std::make_unique<RetailWorldVehicleWorld>(RetailWorldVehicleWorldOwners{
        [this]() { return playerTest.get(); },
        [this]() -> RetailAchievementState & {
            if (!achievementStatePart)
                throw std::logic_error("AchievementManager (K13) call of the K10 vehicle host before the session's "
                                       "achievements.");
            return *achievementStatePart;
        },
        [this]() -> RetailEventManager & { return sessionHost->events(); },
        [this]() -> RetailScriptVm * {
            auto *scripts = sessionHost->scripts();
            return scripts ? &scripts->vm() : nullptr;
        },
        explosion, o.explosionHost, o.ai, o.randomizer});
    // ---- OG-280: the K21 sight, the K25 facade over its K25 / K26 / K44 parts and the K06 Player vehicle part
    // (after the K09 / K45 parts they borrow, before the session host whose CControlManager borrows the facade).
    // K21 (OG-271): LevelObject::canSeeLevelObject / CastRay over s_world, s_type, GetPlayer, Lock::s_lock, the
    // K23 PhysicsBodyData owners, the K20 seats and the K45 controllers.
    levelObjectSightPart = std::make_unique<RetailWorldLevelObjectSight>(RetailWorldSightOwners{
        [this]() -> b2World & { return physicsWorld.world(); }, [this]() -> RetailLevelObjectTables & { return levelTables; },
        [this]() { return playerTest.get(); }, [this]() -> RetailLockInstance & { return *lockInstance; },
        [this](RetailPhysicsOwnerState &owner) -> RetailLevelObject & { return contactHostPart->object(owner); },
        npcVehiclesPart, *vehicleAttributesPart});
    // K25 (OG-213 / OG-253): the on-foot / combat / weapon callees over GetPlayer, the WeaponManager and K03
    // targets (step 9), the K14 PlayerTest::switchWeapon part, the K05 combat view, the K04 vehicleObject, the
    // K21 owner's GetRandomDestination tables, the K09 PhysicAttributes callees and MATERIAL_TYPE_*.
    controlsFootPart = std::make_unique<RetailWorldControlsFoot>(RetailWorldControlsFootOwners{
        [this]() { return playerTest.get(); }, [this]() { return weapons.get(); },
        [this]() -> RetailPlayerTargetHost * { return playerTargetHost.get(); },
        [this]() -> RetailPlayerWeaponHost & { return *playerWeaponHostPart; }, o.playerCombat,
        [this](RetailPlayerObjectWord vehicle) -> std::shared_ptr<RetailCharacterVehicle> {
            if (!playerHostFacade)
                throw std::logic_error("CDrivingControlHandler +8 (RetailPlayerObjectHost::vehicleObject) before "
                                       "GS3DStuff::load step 9 built the Player host.");
            return playerHostFacade->vehicleObject(vehicle);
        },
        [this]() -> RetailRandomPosition & {
            return o.ai.randomPosition("PhysicAttributes::GetRandomDestination 0x31aa5d (CDrivingControlHandler)");
        },
        *vehiclePhysicsPart, &materialTypeTable,
        [this](bool first) { return playerAttack("PlayerTest::attack 0x305a1d").attack(first); }});
    // K26 (OG-214): the driving / radio callees over the K25 identities, the K04 vehicleObject, the K20 seats
    // and the application SoundManager.
    controlsDrivePart = std::make_unique<RetailWorldControlsDrive>(RetailWorldControlsDriveOwners{
        [this](RetailControlObject vehicle) { return controlsFootPart->vehicleWord(vehicle); },
        [this]() -> RetailPlayerObjectHost * { return playerHostFacade.get(); }, npcVehiclesPart, o.audio,
        [this]() -> RetailWorldHud & { return *worldHud; },
        [this](RetailVehicle &vehicle) { playerAttack("Vehicle::shoot 0x310909").vehicleShoot(vehicle); }});
    // K44 (OG-215): the ScriptManager / CHudManager / CameraManager / SoundManager / MenuManager / tutorial
    // callees over this session and the application CameraManager / MenuManager / tutorial owner.
    controlsUiOwners =
        std::make_unique<RetailWorldSessionControlsUiOwners>(*this, o.camera, o.menu, *tutorialPart, npcVehiclesPart,
                                                             o.orientation);
    controlsUiPart = std::make_unique<RetailWorldControlsUi>(*controlsUiOwners);
    controlHostPart = std::make_unique<RetailWorldControlHost>(*controlsFootPart, *controlsDrivePart, *controlsUiPart);
    frontierHost = std::make_unique<Frontier>(*this);
    loadingHostObject = std::make_unique<Loading>(*this);
    loadingCallees = std::make_unique<LoadingCallees>(*this);
    gameStateHost = std::make_unique<GameStateHost>(*this);
    gs3dPart = std::make_unique<RetailWorldGs3d>(RetailWorldGs3dOwners{
        [this] { return playerTest.get(); },
        [this] { return worldLoader ? worldLoader->manager() : nullptr; },
        levelTables,
        [this] { return spawnSystem.get(); },
        *lockInstance,
        [this]() -> RetailEventManager & { return sessionHost->events(); },
        *worldHud,
        [this] { return sessionHost->inCinematic(); },
        eligibleVehiclesPart,
        pickableObjects,
        o.ai,
        *npcCombatBindingsPart,
        [this] { return playerHostFacade.get(); }});
    // OG-280 (K06, OG-204): the Player host's vehicle part over GetPlayer (OG-255: the car-interaction words
    // are the Player's object words), the K45 controllers and the K08 facade (Vehicle::closeDoor).
    playerVehiclePart = std::make_unique<RetailWorldPlayerVehicle>(RetailWorldPlayerVehicleOwners{
        [this]() { return playerTest.get(); }, *vehicleAttributesPart, *vehicleHostPart});
    // OG-239 (K28): the boundary's script game over this session (its owners resolve per call).
    playerRespawnPart = std::make_unique<PlayerRespawn>(*this);
    scriptGameOwners = std::make_unique<RetailWorldSessionScriptGameOwners>(*this);
    scriptGamePart = std::make_unique<RetailWorldScriptGame>(RetailScriptGameWorldOwners{
        *scriptGameOwners, o.files, &o.hud.minimap(), *playerWeaponHostPart, *playerRespawnPart, o.failureCutscenes});
    wantedWorld = std::make_unique<WantedWorld>(*this);
    // ---- OG-254: K41 and K31, in the OG-259 order (the K29 adapter, the K31 hosts; K29 after the session host).
    // K41 (OG-228): SaveGame::SampleAndSave's source over the K28 owners and statics and the session host's
    // Script table (resolved per call: NULL before loadScript).
    saveSourcePart = std::make_unique<RetailWorldSave>(RetailWorldSaveOwners{
        *scriptGameOwners, *scriptGamePart, [this]() -> const RetailScriptVm * {
            auto *scripts = sessionHost ? sessionHost->scripts() : nullptr;
            return scripts ? &scripts->vm() : nullptr;
        }});
    // K31 (OG-218 / OG-259): the session rows resolve this session per call; MenuManager is the application's
    // (hideDialogArrow through the application's MenuRuntime::setDialogArrow); StateMachine::getInstance the
    // application StateMachine (pushState<GSFailure> / <GSBustedMenu> throw at T()); the ScriptManager::setup
    // objects are the K29 host's (the adapter resolves it; it is built after the session host).
    missionFlowSessionPart =
        std::make_unique<RetailWorldMissionFlowSessionBinding>([this]() -> RetailWorldSession & { return *this; });
    missionFlowMenuPart = std::make_unique<RetailWorldMissionFlowMenuBinding>(o.menu, o.mission.setDialogArrow);
    // OG-266: GSFailure / GSBustedMenu (OG-256) over the session's parts (resolved per call) and the K31
    // pushState<GSFailure> / <GSBustedMenu> hook over the application StateMachine.
    failureStateHost = std::make_unique<FailureStateHost>(*this);
    bustedMenuStateHost = std::make_unique<BustedMenuStateHost>(*this);
    missionFlowStatesPart =
        std::make_unique<RetailWorldMissionFlowStateMachine>(o.stateMachine, *failureStateHost, *bustedMenuStateHost);
    scriptManagerObjectsPart =
        std::make_unique<RetailWorldScriptManagerSetupObjects>([this]() -> RetailWorldScriptManagerHost & {
            if (!scriptManagerHostPart)
                throw std::logic_error("ScriptManager::setup 0x33ea88 objects before the session's K29 host.");
            return *scriptManagerHostPart;
        });
    const RetailWorldMissionFlowOwners missionFlowOwners{*missionFlowSessionPart, *missionFlowMenuPart,
                                                         *scriptManagerObjectsPart, *missionFlowStatesPart,
                                                         o.mission.hudSprite, o.mission.screenDimensions};
    rewardHostPart = std::make_unique<RetailWorldRewardHost>(missionFlowOwners); // CHudManager +0xb4 Reward
    o.hud.bindReward(rewardHostPart.get()); // OG-141b: RetailHud's +0xb4 update / draw2d slots
    reviveHostPart = std::make_unique<RetailWorldReviveHost>(missionFlowOwners);
    missionManagerHostPart = std::make_unique<RetailWorldMissionManagerHost>(missionFlowOwners, *reviveHostPart);
    // OG-217 (K30): Mission.cpp's callees over the application's MenuManager / CameraManager / TouchScreen /
    // bIsInCutscene, the session's K11 HUD and (per call) its ScriptManager, WantedLevelManager, Player and
    // K13 state.
    missionSessionPart =
        std::make_unique<RetailWorldMissionSessionBinding>([this]() -> RetailWorldSession & { return *this; });
    missionHostObject = std::make_unique<RetailWorldMissionHost>(RetailWorldMissionOwners{
        *missionSessionPart, o.files, o.menu, o.camera, o.touchScreen, o.hudInCutscene, *worldHud,
        RetailWorldMissionDependencies{*soundPart, *saveSourcePart, rewardHostPart->reward(), *rewardHostPart,
                                       *missionTargetsPart, o.mission.screenDimensions}});
    // OG-264: the Mission's condition objects reach Application::GetHudManager()'s +152 SpyGauge, the
    // application RetailHud (StayBetween / ProtectCar ctors and dtors, opcode 72, the DriveBad HUD calls).
    missionHostObject->conditions().bindSpyGauge(&o.hud);
    // OG-694: Application +0x38, the EventManager a StayBetween attaches to (0x337f06).
    stayBetweenEventsPart = std::make_unique<StayBetweenEvents>(*this);
    missionHostObject->conditions().bindStayBetweenEvents(stayBetweenEventsPart.get());
    boundaryHost = std::make_unique<RetailWorldSessionBoundary>(RetailWorldSessionBoundaryOwners{
        o.files, o.driver, o.camera, o.random, actorGraph, *animators, cityAssets, playerTest, contextWord,
        *scriptGamePart, *missionHostObject, *wantedWorld,
        // OG-377: CCustomSceneManager::drawAll's application owners: the option word, sWindowWidth and the screen
        // size (the CameraManager camera's aspect).
        // OG-381: the option word's CNullDriver part (the boundary's CCommonGLDriver::setOption owns the 0x80 flush),
        // getOption, the driver's material renderers and the device's TickCount (the batch grid's registration).
        [this](std::uint32_t option, bool value) { o.driverOptions.setNullDriverOption(option, value); },
        o.diagnosticDrawAllWindowWidth.value_or(o.windowWidth), // OG-515: drawAll's sort gate (854)
        o.mission.screenDimensions, &o.materialRenderers,
        [this](std::uint32_t option) { return o.driverOptions.getOption(option); },
        [this] { return virtualTimer().tickCount(); },
        // OG-387: CCustomSceneManager +0x3ac after load step 4's clear: GS3DStuff::updateVisibility's renderable list
        // (the step-6 pass's), numbered by the K23 visibility host.
        [this]() -> const std::vector<RetailVisibilityEntry> * { return pass ? &pass->frame().renderables : nullptr; },
        [this]() -> const RetailWorldVisibilityHost * { return visibilityHostPart.get(); }});
    sessionHost = std::make_unique<RetailSessionHost>(RetailSessionOwners{
        o.files, *scenePools, *cGameFactory, character, combat, o.audio, o.camera, *controlHostPart, *frontierHost,
        *boundaryHost, o.mainMenu, playerTest, o.materialRenderers, o.applicationMaterialRenderer,
        o.applicationDrawAll});
    // OG-254 (K29): ScriptManager::setup 0x33ea88 over the setup sprites (intro, cinematics_hud by sWindowWidth,
    // cinematics_char), the application's MenuManager / TouchScreen / bIsInCutscene / CHudManager sprite, the
    // session host's EventManager, the K11 HUD, the K30 Mission host and the K31 Revive slot owner.
    scriptManagerSessionPart = std::make_unique<RetailWorldScriptManagerSessionBinding>(
        [this]() -> RetailWorldSession & { return *this; }, npcVehiclesPart);
    scriptManagerHostPart = std::make_unique<RetailWorldScriptManagerHost>(
        RetailWorldScriptManagerOwners{*scriptManagerSessionPart, o.menu, o.touchScreen, sessionHost->events(),
                                       o.hudInCutscene, *worldHud, o.mission.hudSprite, *missionHostObject,
                                       *missionManagerHostPart, o.scriptManagerTutorials},
        loadRetailScriptManagerSprites(o.files, o.windowWidth));
    // OG-757: what the application's ScriptManager still holds from the game before (RetailScriptManagerKept).
    if (auto *kept = o.scriptManagerTutorials ? o.scriptManagerTutorials->kept() : nullptr) {
        if (kept->revive)
            missionManagerHostPart->restoreRevive(*kept->revive, sessionHost->missionText());
        scriptManagerHostPart->introAnimationObject() = kept->intro;
        sessionHost->scriptManagerInstance().restoreTimers(kept->vehicleNameTimer, kept->achievementTimer);
        sessionHost->setBarAnimations(kept->barAnimations);
        *kept = {};
    }
    // OG-280b (K33, OG-270 / OG-292): the Script VM's RetailScriptHost facade over the K33..K38 parts, in the
    // world_host_script_facade.h order: the parts (their owners resolve this session per call), the facade over
    // its world-row owners (ScriptManager::s_playerTest, GetPlayer, s_gom, s_type, SoundManager, WantedLevelManager,
    // the Mission, the application CameraManager and the session's tutorial owner), then K37 over the facade
    // (RetailScriptFlowFacadeWorld) and the K29 host, bound into the facade.
    // OG-308: Vehicle::disable 0x310fa9 runs over the session, the K21 AI owner and the K20 seats.
    scriptObjectsOwners = std::make_unique<RetailWorldSessionScriptObjectsOwners>(*this);
    scriptObjectsPart = std::make_unique<RetailWorldScriptObjects>(*scriptObjectsOwners);
    // K34: s_gom and the K09 RetailWorldVehiclePhysics (Vehicle::setSpeed 0x30bccd, PhysicAttributes::Init
    // 0x3200f9).
    scriptVehiclesPart = std::make_unique<RetailWorldScriptVehicles>(retailWorldSessionScriptVehicleOwners(*this));
    // K35: the application K21 owner (AIManager::getInstance 0x2dbae9, its AI views, the K20 seats and the K17
    // getOutOfVehicle, which RetailWorldSessionAiParts forwards to this session).
    scriptNpcsOwners = std::make_unique<RetailWorldAiScriptNpcsOwners>(o.ai);
    scriptNpcsPart = std::make_unique<RetailWorldScriptNpcs>(*scriptNpcsOwners);
    scriptPlayerOwners = std::make_unique<RetailWorldSessionScriptPlayerOwners>(*this, o.camera);
    scriptPlayerPart = std::make_unique<RetailWorldScriptPlayer>(*scriptPlayerOwners);
    // K38: the application MenuManager, the session's tutorial owner and the K29 host's ScriptManager +0x28 /
    // +0x38 AnimObjects.
    scriptUiOwners = std::make_unique<RetailWorldSessionScriptUiOwners>(
        *this, o.menu, *tutorialPart,
        RetailScriptUiScriptManagerAnimations{
            [this]() -> RetailAnimObject * { return &scriptManagerHostPart->introAnimationObject(); },
            [this]() -> RetailAnimObject * { return &scriptManagerHostPart->characterAnimation(); }});
    scriptUiPart = std::make_unique<RetailWorldScriptUi>(*scriptUiOwners);
    scriptHostOwners = std::make_unique<RetailWorldSessionScriptHostOwners>(*this, o.camera, *tutorialPart);
    scriptHostPart = std::make_unique<RetailWorldScriptHost>(*scriptHostOwners, *scriptObjectsPart, *scriptVehiclesPart,
                                                             *scriptNpcsPart, *scriptPlayerPart, *scriptUiPart);
    scriptFlowWorld = std::make_unique<RetailScriptFlowFacadeWorld>(*scriptHostPart, *this);
    scriptFlowOwners = std::make_unique<RetailWorldSessionScriptFlowOwners>(*this, *scriptManagerHostPart);
    scriptFlowPart = std::make_unique<RetailWorldScriptFlow>(*scriptFlowOwners, *scriptFlowWorld);
    scriptHostPart->bindFlow(*scriptFlowPart);
    // OG-202 (K24): the camera callees over GetPlayer, the application's MenuManager / TouchScreen /
    // lrand48 stream, the Explosion statics, the K12 SoundManager view, the session host's
    // CControlManager, the K12 vehicle radio host and the K10 GetSpeed; bound into the session host's
    // RetailPlayerCameraHost. OG-277: CHudManager::sniping 0x323abd is the session's K11 RetailWorldHud
    // (the sniper / camera IHud +0x10 / +0x14 of RetailHud).
    cameraPart = std::make_unique<RetailWorldCamera>(RetailWorldCameraOwners{
        [this]() { return playerTest.get(); }, o.menu, o.touchScreen, o.random, explosion, *soundPart,
        [this]() -> RetailControlManager & { return sessionHost->controlManager(); },
        [this]() {
            if (!worldHud)
                throw std::logic_error("CHudManager::sniping 0x323abd (FPSCamera::enter 0x333f86) before the "
                                       "session's K11 HUD.");
            worldHud->sniping();
        },
        [this](RetailVehicle &vehicle) -> std::unique_ptr<RetailVehicleRadioHost> {
            return std::make_unique<RetailWorldVehicleRadioHost>(*soundPart, vehicle);
        },
        [this](RetailLevelObject &object) { return vehicleWorldPart->objectSpeed(object); }});
    sessionHost->playerCameraHost().bindWorld(cameraPart.get());
    spawnHostObject = std::make_unique<RetailWorldSpawnHost>(RetailWorldSpawnOwners{
        o.camera, playerTest, contextWord, [this]() -> RetailWantedLevelManager & { return sessionHost->wantedInstance(); },
        RetailWorldSpawnDependencies{*vehiclePhysicsPart, *vehiclePhysicsPart, o.ai, npcVehiclesPart}});
    worldLoader = std::make_unique<RetailWorldLoader>(RetailWorldLoadOwners{
        o.files, levelTables, *scenePools, actorGraph, *levelTargetHost, *levelTargetHost, *cGameFactory,
        *canonicalCreators, physicsWorld, *sessionHost});
    // OG-239 (K13): AchievementManager over the retail catalogue, reading the loader's
    // GSLoading::s_bGameLoaded at each completion (addCompletedAchievement 0x34520d). OG-479: the application's
    // manager (the menus' state) when one is given, attached to the same word.
    achievementStatePart =
        o.achievements
            ? std::make_unique<RetailAchievementState>(o.achievements->attached(worldLoader->gameLoadedWord()))
            : std::make_unique<RetailAchievementState>(readRetailAchievements(o.files), worldLoader->gameLoadedWord());
    worldAchievements = std::make_unique<RetailWorldAchievements>(*achievementStatePart);
    // OG-219 (K32): WantedLevelManager's callees over the session (events, cinematic, the Player
    // context), its K11 CHudManager WantedMeter and its K13 AchievementManager.
    wantedSessionPart = std::make_unique<RetailWorldWantedSessionBinding>([this]() -> RetailWorldSession & { return *this; });
    wantedHostObject = std::make_unique<RetailWorldWantedHost>(
        RetailWorldWantedOwners{*wantedSessionPart, *worldHud, *worldAchievements, *tutorialPart, {}});
    // OG-281 (K39 / K40): SideMissionManager's statics and their host over the parts above, the K21 owner and its
    // K17 / K20 dependencies, the application MenuManager / TouchScreen, appStates and the bound ScriptManager;
    // the manager reads this session's MATERIAL_TYPE_* table.
    sideMissionsPart = std::make_unique<RetailWorldSideMissions>(RetailWorldSideMissionsOwners{
        *this, o.ai, npcVehiclesPart, *npcHostPart, o.menu, o.touchScreen,
        [this](const char *callee) -> RetailWorldScriptManagerInstance & { return scriptManager(callee); }});
    // OG-407: the side missions' StringManager::getString 0x34bb5d is Application +0x44's too.
    sideMissionsPart->bindStrings(o.strings);
    if (const char *frames = std::getenv("OPENGANGSTAR_CONTROL_WATCH"))
        controlWatch.limit = std::atoi(frames);
}

namespace {
// OG-678: names the running step of ~RetailWorldSession when an error ends it. The try blocks there catch what a step
// throws to its caller. An error in the destructor of an object that a step deletes (a pooled scene, the Player) never
// reaches them: C++ calls std::terminate at that destructor, and the process ended without a reason. The terminate
// handler (the thread's own in the Microsoft runtime) still has the exception and reports it with the step's name. The
// destructor is noexcept itself, so an error of a step without a try block arrives here too.
class TeardownSteps {
  public:
    TeardownSteps() : previous(std::set_terminate(&report)) { step = "~RetailWorldSession"; }
    ~TeardownSteps() { std::set_terminate(previous); }
    TeardownSteps(const TeardownSteps &) = delete;
    TeardownSteps &operator=(const TeardownSteps &) = delete;
    void operator()(const char *next) { step = next; }

  private:
    [[noreturn]] static void report() {
        if (const auto error = std::current_exception()) {
            try {
                std::rethrow_exception(error);
            } catch (const std::exception &e) {
                retailTeardownAbort(step, e.what());
            } catch (...) {
                retailTeardownAbort(step, "an exception that is no std::exception");
            }
        }
        retailTeardownAbort(step, "std::terminate without an exception");
    }
    static thread_local const char *step;
    std::terminate_handler previous;
};
thread_local const char *TeardownSteps::step = "?";
} // namespace

RetailWorldSession::~RetailWorldSession() {
    TeardownSteps step; // OG-678: for the errors no try block below can catch
    step("Application::Quit StateMachine::popState 0x2d63f9");
    // OG-249: Application::Quit 0x2d4cd0 pops the application StateMachine (popState 0x2d63f9 while its
    // size is positive) before GS3DStuff::tearDown. The session's states borrow its parts, so the machine
    // is popped until neither of them is left (every state above them goes first, as in Quit). OG-266: a
    // GSBustedMenu / GSFailure of this session sits above GS3DStuff and is popped first, while every owner its
    // dtor reaches (HUD, ScriptManager binding, CControlManager, Player, MenuManager) is alive. GSBustedMenu::dtor
    // reaches MenuManager::showTexts on the application MenuManager's +0xbc MenuFX (OG-351; a MenuManager host
    // without that MenuFX makes this teardown abort loudly). OG-281: a GSSideMissionMenu the side-mission host
    // pushed is popped with them (its dtor 0x2e33f1 reaches MenuManager::showTexts, CHudManager::show and
    // ScriptManager::resume). OG-351: so is every GSBlockingTutorial of the session's tutorial owner (its dtor
    // 0x2e0cd1 reaches MenuManager::showTexts, CHudManager::unlock and ScriptManager::resume).
    try {
        while (tutorialPart->blockingTutorialState() || missionFlowStatesPart->bustedMenuState() ||
               missionFlowStatesPart->failureState() ||
               sideMissionsPart->menuLive() || gsLoading || gs3dStuff)
            o.stateMachine.popState();
    } catch (const std::exception &e) {
        retailTeardownAbort("Application::Quit StateMachine::popState 0x2d63f9", e.what());
    }
    // OG-141: the application RetailHud outlives the session's input binding (OG-141b: and its Reward host).
    step("GS3DStuff::tearDown CHudManager bindings");
    o.hud.bindInput(nullptr);
    o.hud.bindReward(nullptr);
    // OG-486: GS3DStuff::unload's first steps (tearDown has neither): 0x2de922..0x2de92a CControlManager::lock
    // 0x32d1bd on Application +0x48, then 0x2de92e..0x2de936 ScriptManager::getRace 0x33d0a9 ->Race::reset 0x3386c9
    // (no NULL test: the quit to the main menu runs on a loaded game, after loadMissions).
    if (teardown == Teardown::unload) {
        step("GS3DStuff::unload CControlManager::lock / Race::reset");
        try {
            sessionHost->controlManager().lock();
            scriptFlowPart->raceReset();
        } catch (const std::exception &e) {
            retailTeardownAbort("GS3DStuff::unload CControlManager::lock / Race::reset", e.what());
        }
    }
    // GS3DStuff::unload 0x2de944 / tearDown 0x2df426: AIManager::getInstance()->clean() 0x3406a9
    // before GameObjectManager::Clear (the session ends with the world it loaded). OG-372: tearDown runs it whatever
    // the load reached (AIManager::getInstance 0x2df424 builds the manager if nothing did); the owner reads this
    // session's EventManager (Application +0x38) per call.
    step("GS3DStuff::tearDown AIManager::clean 0x3406a9");
    try {
        o.ai.clean();
    } catch (const std::exception &e) {
        retailTeardownAbort("GS3DStuff::tearDown AIManager::clean 0x3406a9", e.what());
    }
    // OG-486: GS3DStuff::unload 0x2de919 (the quit to the main menu, beginUnload) runs ScriptManager::getInstance()->
    // unload() 0x33fcb0 here (call 0x2de94c), between AIManager::clean and GameObjectManager::Clear: the four
    // ScriptManager AnimObjects to animation -1, s_playerTest, the Race, the Mission with its conditions and the
    // scripts (unloadScriptManager). GS3DStuff::tearDown 0x2df419, which Application::Quit runs, has no
    // ScriptManager::unload call: its ScriptManager step is tearDown 0x33fda9 (below, after Clear), so its Clear meets
    // the Mission's conditions alive and nothing reads them again.
    if (teardown == Teardown::unload) {
        step("GS3DStuff::unload ScriptManager::unload 0x33fcb0");
        try {
            unloadScriptManager();
        } catch (const std::exception &e) {
            retailTeardownAbort("GS3DStuff::unload ScriptManager::unload 0x33fcb0", e.what());
        }
    } else
        tearDownClearBegun = true;
    // OG-243: GameObjectManager::Clear 0x314fa0 (GS3DStuff::tearDown call 0x2df432 on s_gom, loaded at 0x2df430;
    // GS3DStuff::unload call 0x2de958): list0, list2, list1 while s_gom is set and every session owner is alive; the
    // loader then releases the emptied manager with its member.
    if (auto *gom = worldLoader->manager()) {
        step("GS3DStuff::tearDown GameObjectManager::Clear 0x314fa0");
        try {
            gom->lists().clearLists();
        } catch (const std::exception &e) {
            retailTeardownAbort("GS3DStuff::tearDown GameObjectManager::Clear 0x314fa0", e.what());
        }
    }
    // OG-380: the rest of GS3DStuff::tearDown 0x2df419 (llvm-objdump --mcpu=arm1136jf-s of the pinned
    // libsanangeles.so), call by call. A step with a native owner runs here, in the original's order; a step whose
    // native owner is a session member (or an application owner) is named where the original runs it, with the
    // member that frees it (WORLD_LOAD.md "GS3DStuff::tearDown order").
    // 0x2df436 / 0x2df43a: SceneNodeManager::getInstance 0x321b21 ->tearDown 0x3221ad deletes every pool (its Nodes
    // remove and drop their scenes) and clears the vector and the name map. OG-384: run here. Each pool Node owns its
    // scene's construction reference, as in the original (Node D2 0x3215f1: remove(), drop()). An object holds a pooled
    // scene only while it is spawned and listed (LevelObject::disable 0x316e81, Character::OnDespawn 0x2f2a0d and
    // Vehicle::OnDespawn 0x310f3a drop it), so Clear above has deleted every holder. What outlives this point holds
    // none: the s_spawnPool instances (despawned or clean()ed, never grabbed), playerTest and the WeaponManager's
    // weapons (Load-constructed scenes). A later SceneNodeManager::drop finds no pool and returns false (0x3219e6
    // bounds the id by the emptied vector). The GameObjectManager's objects in no list are destroyed with the
    // loader's manager, which aborts on one still holding a pooled scene (RetailGameObjectManager's destructor). The
    // emptied pool manager goes with `scenePools` (its destructor 0x322209 runs tearDown again on nothing).
    step("GS3DStuff::tearDown SceneNodeManager::tearDown 0x3221ad");
    scenePools->tearDown();
    // 0x2df43e / 0x2df442: ScriptManager::getInstance ->tearDown 0x33fda9 (retail_script_manager_draw.h: frees
    // only). Native owners: the K29 RetailWorldScriptManagerHost (skip VirtualButton, AnimObjects, ASprites) and
    // the session host's raceObject / missionObject / scriptExecution, released with those members (OG-486: on the
    // unload path GS3DStuff::unload has no tearDown step; unloadScriptManager deleted them before Clear).
    // 0x2df446 / 0x2df44a: MenuManager::getInstance ->tearDown 0x2e6149 (the rental entries, MenuFX::ClearStates,
    // the +0x1a4 widgets, delete MenuFX +0xbc, RenderFX::Finalize, the s_textures removeTexture loop) is the
    // application MenuManager's, which outlives the session (RetailWorldSessionOwners::menu): no session step.
    // 0x2df44e..0x2df484: GS3DStuff::lightsNodes (each node's remove(), vt+0x78, then the array freed): the
    // session's RetailVisibilityWorld lights (ids, no scene nodes), released with `visibility`.
    // 0x2df486..0x2df49a: freeGameData(root) 0x2dbfe5 deletes every scene node's CollisionBodyDef game data:
    // natively the step-4 RetailGs3dCollisionBodies (collisionBodiesPart), released with that member.
    // 0x2df49e..0x2df4b4: GS3DStuff::sunNode->drop(): the boundary's step-4 sun node (world_host_boundary.h
    // sunNode, a CityNode the city scene owns), released with cityScenePart / cityAssets.
    // 0x2df4b6 / 0x2df4ba: CameraManager::getInstance 0x332539 ->clean 0x332011, whatever the load reached (the
    // application CameraManager: ~FollowCamera releases its +0x24 PhysicAttributes in this world's terrain, and the
    // next getInstance builds CameraManager(50, 8000, fov, 0)). Before ClearAllSpawnInstances and the Player.
    step("GS3DStuff::tearDown CameraManager::clean 0x332011");
    try {
        sessionHost->unloadCamera();
    } catch (const std::exception &e) {
        retailTeardownAbort("GS3DStuff::tearDown CameraManager::clean 0x332011", e.what());
    }
    // 0x2df4be: PhysicAttributes::Clean 0x31e0c9 (the s_heightmap neighbour / cliff / overlap / node-cost arrays,
    // then s_heightmap->drop()): natively worldNavigation, heightTerrain and the heightmap binding, released with
    // those members.
    // 0x2df4c2: Character::cleanTimelineController 0x2f14c1: s_timelineController->drop(), = NULL (the fists combat
    // sequence survives). Before step 2 there are no animation globals and s_timelineController is NULL.
    step("GS3DStuff::tearDown Character::cleanTimelineController 0x2f14c1");
    if (animationGlobals)
        animationGlobals->clearSharedTimeline();
    // 0x2df4c6: Lock::clean 0x2fd055: delete s_lock, s_lock = NULL (OG-190: lock()).
    step("GS3DStuff::tearDown Lock::clean 0x2fd055");
    lockInstance->clean();
    // 0x2df4ca..0x2df4d2: SafeDelete(sceneOcttree): the step-6 RetailVisibilityOctTree (tree), released with that
    // member after the visibility pass that borrows it.
    // OG-372: SpawnPoint::ClearAllSpawnInstances 0x307029 (call 0x2df4d4) before `delete playerTest`
    // (0x2df4d8..0x2df4e8), so the pooled objects' destructors still see GetPlayer() (a pooled Vehicle's
    // cleanupSounds compares its NULL driver with it). Before step 2 builds the spawn system the original's
    // s_spawnPool holds 256 NULL slots and s_spawnMetatypes is NULL, so the call frees nothing.
    if (spawnSystem) {
        step("GS3DStuff::tearDown SpawnPoint::ClearAllSpawnInstances 0x307029");
        try {
            spawnSystem->clearAllSpawnInstances();
        } catch (const std::exception &e) {
            retailTeardownAbort("GS3DStuff::tearDown SpawnPoint::ClearAllSpawnInstances 0x307029", e.what());
        }
    }
    // 0x2df4d8..0x2df4e8: delete playerTest (vt+8), playerTest = NULL. The Player borrows the manager's level world
    // and the step-9 owners, which go with their members after it.
    step("GS3DStuff::tearDown delete playerTest 0x2df4d8");
    playerTest.reset();
    // 0x2df4ea: PhysicAttributes::CleanWorld 0x319e51 (delete s_contactListener, s_contactFilter, DestroyBody
    // s_groundBody, SafeDelete s_world, delete[] s_PoolID): natively listener, filter and physicsWorld, released
    // with those members after every owner of a body.
    // 0x2df4ee..0x2df508: s_TrailMgr->CleanUp() 0x349149, delete s_TrailMgr, s_TrailMgr = NULL.
    step("GS3DStuff::tearDown TrailManager::CleanUp 0x349149");
    sessionHost->deleteTrailManager();
    // 0x2df50a: LevelObject::freeHighlights 0x316909 (delete[] s_highlights / s_highlightsIcons): the session host's
    // RetailLevelObjectHighlights (highlights()), released with sessionHost. 0x2df50e..0x2df514: Map::getInstance ->clean
    // 0x328b11, 0x2df518: CarSounds::Clean 0x35020d, 0x2df51c..0x2df522: SoundManager::getInstance ->clear 0x352751,
    // and the five visibility arrays (0x2df526..0x2df590): the application's Map texture, CarSounds callbacks and
    // SoundManager outlive the session; the visibility arrays are the session's RetailVisibilityPass (pass).
    // OG-202: the K24 part is released before the session host whose camera host it is bound into.
    step("~RetailWorldSession camera binding");
    sessionHost->playerCameraHost().bindWorld(nullptr);
}

RetailWorldLoadHost &RetailWorldSession::frontier() { return *frontierHost; }

RetailWorldPlayerAttack &RetailWorldSession::playerAttack(const char *callee) {
    if (!playerAttackPart)
        throw std::logic_error(std::string(callee) + " before GS3DStuff::load step 9 built the Player's attack part.");
    return *playerAttackPart;
}

// ---------------------------------------------------------------- OG-254: GS3DStuff::update rows 12 / 16
// OG-280b: the Script VM's world calls (Script::execute 0x33cf55's opcodes) reach the ScriptManager / Mission /
// game singletons directly in the original; natively they are the VM's bound RetailScriptHost. The session binds
// its K33 facade for the ScriptManager::update and restores the previous binding after it (a ScriptManager call
// reached from a script command, RetailScriptExecution::withHost, restores the facade the same way).
void RetailWorldSession::updateScripts(std::int32_t elapsed) {
    auto *scripts = sessionHost->scripts();
    if (!scripts) // RetailSessionHost::updateScripts throws the before-loadScript stop
        return sessionHost->updateScripts(*scriptManagerHostPart, elapsed);
    auto &vm = scripts->vm();
    struct Rebind {
        RetailScriptVm &vm;
        RetailScriptHost *previous;
        ~Rebind() { vm.bind(previous); }
    } rebind{vm, vm.boundHost()};
    vm.bind(scriptHostPart.get());
    sessionHost->updateScripts(*scriptManagerHostPart, elapsed);
}

// ---------------------------------------------------------------- OG-280b: tutorial owner, Mission targets
// MenuManager::setTutorialIds 0x2e3e8d: str r1, [r0, #0x48]; str r2, [r0, #0x4c].
void RetailWorldSessionTutorial::setTutorialIds(std::int32_t first, std::int32_t second) {
    manager.setTutorialIds(first, second);
}
// StateMachine::getInstance 0x2d44c5 ->pushState<GSBlockingTutorial> 0x3391f1 (retailPushGSBlockingTutorial). The
// record is set when the state is created, before _pushState, so a ctor exception (the state pushed and owned by
// the machine) leaves it recorded; the state's destructor clears it (a refused push deletes the state).
void RetailWorldSessionTutorial::pushBlockingTutorial() {
    const auto record = live;
    const auto self = std::make_shared<RetailGSBlockingTutorial *>(nullptr); // this push's state
    (void)retailPushGSBlockingTutorial(
        sm, stateHost,
        [record, self] {
            const auto it = std::find(record->begin(), record->end(), *self);
            if (it != record->end())
                record->erase(it);
        },
        [record, self](RetailGSBlockingTutorial &state) {
            *self = &state;
            record->push_back(&state);
        });
}

std::optional<RetailMissionTargetState> RetailWorldSessionMissionTargets::target(std::string_view name) {
    auto *manager = s.loader().manager();
    if (!manager)
        throw std::logic_error("Mission condition target \"" + std::string(name) +
                               "\": GameObjectManager::GetGameObjectByName 0x315069 on a NULL s_gom (before "
                               "GameObjectManager::Setup).");
    auto *entry = manager->lists().getGameObjectByName(name, false);
    if (!entry)
        return std::nullopt;
    auto *level = dynamic_cast<RetailLevelObject *>(entry);
    if (!level)
        throw std::logic_error("Mission condition target \"" + std::string(name) +
                               "\": the GameObjectManager list holds an object that is not a LevelObject.");
    const auto object = RetailWorldScriptGame::handle(level);
    RetailMissionTargetState state;
    // vt+0x30 GetPosition. OG-685: an object without a scene (an NPC far from the Player) is asked only when a distance
    // condition calls it. Its own override answers: a seated NPC stands where its Vehicle does (0x2fd70d).
    const auto position = [&objects = s.scriptObjects(), object] {
        const auto value = objects.position(object);
        return std::array<float, 3>{value.x, value.y, value.z};
    };
    if (level->sceneNode() || dynamic_cast<RetailTransformation *>(level)) // the latter keeps its own (0x30783d)
        state.position = position();
    else
        state.getPosition = position;
    state.dead = s.scriptObjects().isDead(object); // vt+0x54 isDead
    state.exploded = dynamic_cast<RetailVehicle *>(level) && s.scriptVehicles().vehicleExploding(object); // +0x1a5
    state.photographed = s.scriptObjects().isPhotographed(object); // vt+0x68 isPhotographed
    return state;
}

RetailVisibilityBox RetailWorldSession::visibilityBox() {
    // CameraManager::getInstance 0x332538, getCamera 0x331dd5 (+8, the application CameraManager node), vt+0x150
    // getViewFrustum, boundingBox +0x6c..+0x80 (0x2dd83e..0x2dd858).
    return viewFrustum("GS3DStuff::updateVisibility 0x2dd7e1").boundingBox;
}

RetailVisibilityFrustum RetailWorldSession::viewFrustum(const char *caller) {
    // CameraManager::getCamera 0x331dd5 (+8, the application CameraManager node) vt+0x150 getViewFrustum 0x256369: the
    // ViewArea (+0x178) as the camera's last OnRegisterSceneNode 0x256fbd (drawAll 0x2d8832) stored it (OG-369 /
    // OG-377: RetailWorldSessionBoundary::cameraOnRegisterSceneNode).
    const auto &stored = boundary().cameraViewFrustum();
    if (!stored)
        throw std::logic_error(std::string(caller) + ": CCameraSceneNode::getViewFrustum 0x256369 before the camera's "
                                                     "first OnRegisterSceneNode 0x256fbd (CCustomSceneManager::drawAll): "
                                                     "the ViewArea is the SViewFrustum ctor 0x25662c's, whose "
                                                     "cameraPosition.Y is never written, before load step 5, then "
                                                     "onChangedSceneManager 0x257169's recalculateViewArea (not "
                                                     "modelled).");
    return *stored;
}

const RetailVisibilityFrame &RetailWorldSession::updateVisibility(std::uint32_t elapsedMs) {
    // GS3DStuff::updateVisibility 0x2dd7e1 over the step-6 visibility arrays (OctTreeAABB, Last* arrays).
    if (!pass)
        throw std::logic_error("GS3DStuff::updateVisibility 0x2dd7e1 before GS3DStuff::load step 6 allocated the "
                               "visibility arrays.");
    return pass->update(*visibilityHostPart, visibilityBox(), elapsedMs);
}
RetailLoadingHost &RetailWorldSession::loadingHost() { return *loadingHostObject; }

void RetailWorldSession::bindManagerOwners() {
    if (spawnSystem || !worldLoader->manager())
        return;
    // After GameObjectManager::Setup (step 2), before LoadSpawnPoints (step 3).
    auto &manager = *worldLoader->manager();
    spawnSystem = std::make_unique<RetailSpawnPointSystem>(manager, *spawnHostObject, o.randomizer, worldNavigation);
    weaponGameObjects = std::make_unique<RetailWeaponGameObjects>(manager);
    canonicalCreators->bindSpawnPoints(*spawnSystem);
    canonicalCreators->bindWeaponObjects(*weaponGameObjects);
    // OG-486 (replaces OG-475's release on every D2): the manager asks levelObjectDestroyGuard before each preflighted
    // destroy (RemoveAndDestroy, the lists' Clear, the spawn pool, the Weapons), which throws for a Vehicle a live
    // DriveWell condition holds outside the GS3DStuff::tearDown Clear. The objects in no list (the manager's
    // destructor, which no preflight reaches) are checked at their D2: there a refusal aborts (retailTeardownAbort).
    // The manager goes with worldLoader, before scriptFlowWorld and missionHostObject (declared earlier).
    manager.setDestroyGuard([this](RetailLevelObject &object) { levelObjectDestroyGuard(object); });
    manager.setDestroying([this](RetailLevelObject &object) {
        try {
            levelObjectDestroyGuard(object);
        } catch (const std::exception &e) {
            retailTeardownAbort("GameObjectManager D2 of an object in no list", e.what());
        }
        // OG-661: Vehicle D2 0x311499 up to its Player block (0x3114f0) runs here, while the car is still owned: the
        // Player's stopDriving, the control handler and the EvPlayer listeners all reach it through references that
        // expire with the last owner.
        if (auto *vehicle = dynamic_cast<RetailVehicle *>(&object)) {
            try {
                vehicle->beginDestruction();
            } catch (const std::exception &e) {
                retailTeardownAbort("Vehicle D2 0x311499 (its sounds, minimap and Player block)", e.what());
            }
        }
    });
}

bool RetailWorldSession::driveWellHeld(const RetailVehicle &vehicle) {
    if (!scriptFlowWorld || !missionHostObject)
        return false;
    const auto *adapter = scriptFlowWorld->driveWellAdapterOf(vehicle);
    if (!adapter)
        return false; // no condition (nor opcode 86) ever read this Vehicle
    const auto &conditions = missionHostObject->conditions();
    for (std::size_t slot = 0; slot < conditions.size(); ++slot)
        if (const auto *driveWell = conditions.driveWell(slot))
            if (!driveWell->destroyed() && &driveWell->vehicle() == adapter)
                return true;
    return false;
}

void RetailWorldSession::levelObjectDestroyGuard(RetailLevelObject &object) {
    if (tearDownClearBegun)
        return; // GS3DStuff::tearDown: the original's Clear frees a held car too; no condition reads it again
    const auto *vehicle = dynamic_cast<const RetailVehicle *>(&object);
    if (!vehicle || !driveWellHeld(*vehicle))
        return;
    const char *name = object.name();
    throw std::logic_error(
        "OG-486: GameObjectManager would destroy the Vehicle " + std::string(name ? name : "(unnamed)") +
        " while a MissionConditionDriveWell (ctor 0x337151, raw Vehicle* at +4) still reads it. The original frees a "
        "Vehicle only in GameObjectManager::Clear 0x314fa0 / SpawnPoint::ClearAllSpawnInstances 0x307029, after "
        "ScriptManager::unload 0x33fcb0 deleted the Mission (GS3DStuff::unload) or with no update after "
        "(GS3DStuff::tearDown); GameObjectManager::RemoveAndDestroy 0x315f05 never gets one (OG-472).");
}

void RetailWorldSession::unloadScriptManager() {
    // ScriptManager::unload 0x33fcb0 (llvm-objdump --mcpu=arm1136jf-s of the pinned libsanangeles.so):
    // 0x33fcb2..0x33fcdc: AnimObject::SetAnim(-1) 0x3493d9 on +0x34 (vehicle name), +0x2c (cinematic bars), +0x38
    // (cinematic character), +0x30, in that order (the K29 host's AnimObjects).
    auto &k29 = *scriptManagerHostPart;
    k29.vehicleNameAnimationObject().setAnim(-1);
    k29.cinematicBars().setAnim(-1);
    k29.characterAnimation().setAnim(-1);
    k29.unknown48Animation().setAnim(-1);
    // 0x33fce0..0x33fd76: s_playerTest, the Race, the Mission (its conditions' D0s through the K30 host), the scripts
    // and the statics (RetailSessionHost::unloadScriptManager). The K37 Race view goes with the Race.
    const auto barAnimations = sessionHost->barAnimations(); // the Script VM's, which goes with the scripts
    sessionHost->unloadScriptManager(*missionHostObject, missionHostObject->conditions());
    scriptFlowPart->deleteRace();
    // OG-757: unload leaves the +0x40 Revive, the +0x28 intro AnimObject, +0x50, +0x54, +0x58 and +0x68 to the next game.
    if (auto *kept = o.scriptManagerTutorials ? o.scriptManagerTutorials->kept() : nullptr) {
        kept->revive = missionManagerHostPart->takeRevive();
        kept->intro = k29.introAnimationObject();
        kept->vehicleNameTimer = sessionHost->scriptManagerInstance().vehicleNameTimer();
        kept->achievementTimer = sessionHost->scriptManagerInstance().achievementTimer();
        kept->barAnimations = barAnimations;
    }
}

void RetailWorldSession::enterLoading() {
    if (gsLoading || gs3dStuff)
        throw std::logic_error("StateMachine::switchState<GSLoading> 0x2e7479 while a state of this world session is on "
                               "the application StateMachine.");
    // operator new(0xc) and GSLoading() 0x2e2dd1, then _switchState 0x2d6649.
    auto *state = new RetailGSLoading(RetailGSLoadingOwners{loadingState, *loadingCallees},
                                      [this] { gsLoading = nullptr; });
    gsLoading = state;
    try {
        o.stateMachine._switchState(state);
    } catch (...) {
        if (!state->entered())
            delete state; // not pushed: a dtor callback of a state below threw
        throw;
    }
}

bool RetailWorldSession::update(double elapsedMs) {
    if (!gsLoading && !gs3dStuff)
        throw std::logic_error("RetailWorldSession::update without a GSLoading or GS3DStuff of this session on the "
                               "application StateMachine (enterLoading first).");
    switchedToGame = false;
    o.stateMachine.update(elapsedMs);
    bindManagerOwners();
    releaseGoneVehicle();
    if (controlWatch.limit > 0)
        watchControls();
    return switchedToGame;
}

// OG-701, a deliberate deviation: a car that a script disables in a cinematic while the Player is getting out of it stays in
// +192 and in the MiniMap's +0x44, because Vehicle::disable 0x310fd6 asks PlayerTest::getVehicle 0x301231, which answers NULL
// there. It has no scene any more, and the next readers of its position (SpawnPoint's centers, the MiniMap) go through the NULL
// scene node. Here both words let go of it; the interaction then ends with finishedStopDriving 0x301df9 as it does for a car
// disabled outside a cinematic.
void RetailWorldSession::releaseGoneVehicle() {
    if (!playerTest)
        return;
    auto &car = playerTest->carState();
    if (car.carState != RetailPlayerCarState::none && car.vehicle &&
        !playerTest->objectWords().require(car.vehicle, "OG-701: the car the Player leaves").sceneNode())
        playerTest->setVehicleWord({});
    if (followed && followed != playerTest.get() && !followed->sceneNode())
        followed = playerTest.get();
}

// ---------------------------------------------------------------- OG-701: the diagnostic for automated runs
std::string RetailWorldSession::ControlWatch::frame(const Frame &now) {
    const auto count = [&](int &frames, bool held) {
        frames = held && !now.busy ? frames + 1 : 0;
        return frames == limit; // once per episode
    };
    const bool lost = count(locked, now.locked && !now.dead), stuck = count(inCar, now.carState != 0 && !now.dead),
               unfailed = count(dead, now.dead);
    if (!lost && !stuck && !unfailed)
        return {};
    return "OPENGANGSTAR_CONTROL_WATCH: " +
           std::string(unfailed ? "health 0 without a failure" : lost ? "the controls are locked" : "a car interaction does not end") +
           " for " + std::to_string(limit) + " frames";
}

void RetailWorldSession::watchControls() {
    if (!gs3dStuff || !playerTest || !sessionHost->scripts())
        return;
    ControlWatch::Frame now;
    now.busy = sessionHost->cinematicState() != 0 || o.menu.getDepth() > 0 || missionFlowStatesPart->failureState() ||
               missionFlowStatesPart->bustedMenuState() || tutorialPart->blockingTutorialState() || sideMissionsPart->menuLive();
    now.locked = sessionHost->controlManager().isLocked();
    now.dead = playerTest->getHealth() <= 0;
    now.carState = playerTest->carState().carState;
    const auto line = controlWatch.frame(now);
    if (!line.empty())
        std::cerr << line << ": car state " << now.carState << ", animation " << playerTest->currentAnimationId() << ", next "
                  << playerTest->carState().nextAnimation << ", flags 0x" << std::hex << playerTest->flags240() << std::dec
                  << ", health " << playerTest->getHealth() << std::endl;
}
