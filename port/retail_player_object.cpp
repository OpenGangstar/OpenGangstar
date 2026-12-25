#include "retail_player_object.h"

#include "retail_actor_animation.h"
#include "retail_actor_heading.h"
#include "retail_actor_material.h"
#include "retail_actor_position.h"
#include "retail_actor_scene.h"
#include "retail_actor_graph.h"
#include "retail_game_object_list.h"
#include "retail_scene.h"
#include "retail_vehicle.h"
#include "retail_world_load.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace {
using Point = RetailActorHeadingPoint;

[[noreturn]] void nullDereference(const char *where) {
    throw RetailPlayerNullDereference(std::string("PlayerTest NULL dereference: ") + where);
}
Point sub(const Point &a, const Point &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
} // namespace

// ---- the OG-140 car state machine's self calls, answered by this Character -------------------
struct RetailPlayerObject::CarHost final : RetailPlayerHost, RetailPlayerCombatCases {
    RetailPlayerObject &p;
    RetailPlayerObjectHost &h;
    CarHost(RetailPlayerObject &player, RetailPlayerObjectHost &host) : p(player), h(host) {}
    void switchAnimCombatCase(std::int32_t animation) override { p.switchAnimCombatCase(animation); }

    RetailPlayerVehicleFields vehicleFields(RetailPlayerObjectWord v) override { return h.vehicleFields(v); }
    bool isInCinematic() override { return h.isInCinematic(); }
    bool areBlockingCommandsSkipped() override { return h.areBlockingCommandsSkipped(); }
    void playerDrives(RetailPlayerObjectWord v) override { h.playerDrives(v); }
    void lockControls() override { h.lockControls(); }
    void unlockControls() override { h.unlockControls(); }
    void enterCar(bool camera) override { h.enterCar(camera); }
    void exitCar(bool camera) override { h.exitCar(camera); }
    void switchHudWeapon() override { h.switchHudWeapon(); }
    void cameraFollowPlayer() override { h.cameraFollowPlayer(); }
    void cameraGoBehind(RetailPlayerObjectWord v) override { h.cameraGoBehind(v); }
    void cameraGoToSide(bool left) override { h.cameraGoToSide(left); }
    void setTouchScreenInputs(bool on) override { h.setTouchScreenInputs(on); }
    void raisePlayerEvent(std::int32_t id) override { h.raisePlayerEvent(id); }
    void playSound(std::int32_t sound, bool loop) override { h.playSound(sound, loop); }
    void stopSound(std::int32_t sound) override { h.stopSound(sound); }
    void setDoorVehicle(RetailPlayerObjectWord v) override { h.setDoorVehicle(v); }
    bool switchCombatAnimation() override { return h.switchCombatAnimation(); }
    // Character::isCurrentAnimation / getSpecificAnimation / setAnimation on THIS Character.
    bool isCurrentAnimation(std::int32_t id) override { return p.isCurrentAnimation(id); }
    std::int32_t specificAnimation(std::int32_t id) override { return p.getSpecificAnimation(id); }
    void setAnimation(RetailPlayerObjectWord actor, std::int32_t id, float speed, bool loop, bool force,
                      bool mirror) override {
        if (actor)
            h.setAnimation(actor, id, speed, loop, force, mirror); // another Character (the driver)
        else
            p.setAnimation(id, speed, loop, force, mirror);         // vt+0xa0 on this Character
    }
    void setAnim(std::int32_t id, bool loop, bool force, bool mirror, float speed) override {
        p.setAnim(id, loop, force, mirror, speed);
    }
    void removeCollisions() override {
        p.note("Character::removeCollisions");
        p.removeCollisions();
    }
    void resetCollisions() override {
        p.note("Character::resetCollisions");
        p.resetCollisions();
    }
    void positionInVehicle(bool left) override { h.positionInVehicle(left); }
    void moveToDoor(RetailPlayerObjectWord v, RetailPlayerDoor door) override { h.moveToDoor(v, door); }
    void syncBodyToPosition() override { h.syncBodyToPosition(); }
    void faceAwayFromVehicleRight(RetailPlayerObjectWord v) override { h.faceAwayFromVehicleRight(v); }
    // switchAnim cases 7/8/13..16: rotation.rotationFromTo((0,0,1), absolute column 2);
    // SetRotation(rotation * GetRotation()) (LevelObject vt+0x48, vt+0x34).
    void alignRotationToSceneUp() override { p.alignRotationToSceneUp(); }
    void rotateSceneToVehicle(RetailPlayerObjectWord v) override { h.rotateSceneToVehicle(v); }
    void copyVehiclePhysicInfo(RetailPlayerObjectWord v) override { h.copyVehiclePhysicInfo(v); }
    void setTarget(bool camera) override { p.setPlayerTarget(nullptr, camera); } // _SetTarget(0, camera)
    std::int32_t ambientSound() override { return p.getAmbientSound(); }
    void showWeapon(bool visible) override {
        // getWeapon()->show() / hide() on the current WeaponManager weapon.
        auto *weapon = p.currentWeapon();
        if (!weapon)
            nullDereference("getWeapon()->show/hide");
        p.note(visible ? "Weapon::show" : "Weapon::hide");
        visible ? weapon->show() : weapon->hide();
    }
    bool weaponUsableFromVehicle() override {
        auto *weapon = p.currentWeapon();
        if (!weapon)
            nullDereference("getWeapon()->getWeaponType");
        const auto type = weapon->weaponType();
        p.note("WeaponManager::isWeaponUsableFromVehicle(" + std::to_string(type) + ")");
        return p.owners.weapons.isWeaponUsableFromVehicle(type);
    }
    void hideMesh() override { p.hideMesh(); }
    void showMesh() override { p.showMesh(); }
    void justStoleCar(RetailPlayerObjectWord v) override { h.justStoleCar(v); }
    // PlayerTest::setVehicle (vt): the Character store precedes this call's bookkeeping; RetailPlayer
    // stores its own `vehicle` (the same field) right after, with the same value.
    void setVehicle(RetailPlayerObjectWord v) override { p.setVehicleWord(v); }
    std::uint32_t lrand48() override { return h.lrand48(); }
    std::int32_t metatype(RetailPlayerObjectWord o) override { return h.metatype(o); }
    void immobilize(RetailPlayerObjectWord v) override { h.immobilize(v); }
    void mobilize(RetailPlayerObjectWord v) override { h.mobilize(v); }
    void openDoor(RetailPlayerObjectWord v, bool left) override { h.openDoor(v, left); }
    void openDoorFromInside(RetailPlayerObjectWord v, bool left) override { h.openDoorFromInside(v, left); }
    void closeDoor(RetailPlayerObjectWord v, bool left) override { h.closeDoor(v, left); }
    RetailPlayerDoor nearestDoor(RetailPlayerObjectWord v) override { return h.nearestDoor(v); }
    void setDriverToPlayer(RetailPlayerObjectWord v) override { h.setDriverToPlayer(v); }
    void vehicleStartDriving(RetailPlayerObjectWord v) override { h.vehicleStartDriving(v); }
    void vehicleStopDriving(RetailPlayerObjectWord v) override { h.vehicleStopDriving(v); }
    float vehicleSpeed(RetailPlayerObjectWord v) override { return h.vehicleSpeed(v); }
    // ---- OG-179: teleportTo / ResetPlayerTest
    void vehicleStop(RetailPlayerObjectWord v) override { h.vehicleStop(v); }
    void clearDoorVehicle() override { h.clearDoorVehicle(); }
    void storeFacingFromFront() override {
        // facing = GetFront() (LevelObject vt+0x3c GetFront 0x31782d on this Character).
        const auto front = p.getFront();
        p.facing = {front[0], front[1], front[2]};
    }
    void setCameraOffset(const std::array<float, 3> &offset) override { p.cameraOffset = offset; } // 0x2f1771
    void hudWalking() override { h.hudWalking(); }
    void setSceneRotation(const std::array<float, 4> &rotation) override { p.scene().root().setRotation(rotation); }
    void setPosition(const std::array<float, 3> &position) override { p.setPosition(position); } // 0x2f2c61
    std::array<float, 3> position() override {
        const auto at = p.getPosition();
        return {at[0], at[1], at[2]};
    }
    void initPhysicAttributes(std::uint16_t material, std::uint16_t triangle,
                              const std::array<float, 3> &position) override {
        h.initPhysicAttributes(material, triangle, position);
    }
    // ---- OG-594 / OG-603: onTargetCancelled / the Update move-to block / moveTo. The block's PlayerTest::moveTo
    // goes to the owner of this Player's Vehicle words (RetailPlayerObjectHost::moveTo); the world session runs
    // the one body there through moveToVehicle, which binds `doors` for the three door reads.
    RetailPlayerMoveToDoors *doors = nullptr;
    RetailPlayerMoveToDoors &moveToDoors(const char *callee) {
        if (!doors)
            throw std::logic_error(std::string(callee) + " outside PlayerTest::moveTo 0x302361 (no door reads bound: "
                                                         "RetailPlayerObject::moveToVehicle binds them).");
        return *doors;
    }
    bool runMoveTo(RetailPlayer &player, RetailPlayerObjectWord v) override {
        if (&player != &p.car)
            throw std::logic_error("PlayerTest::moveTo 0x302361 on another Player's car state.");
        return h.moveTo(v);
    }
    std::array<float, 3> doorPosition(RetailPlayerObjectWord v, RetailPlayerDoor door) override {
        return moveToDoors("ISceneNode::getAbsolutePosition (door dummy vt+0xb8)").doorPosition(v, door);
    }
    bool isDoorClear(RetailPlayerObjectWord v, bool left) override {
        return moveToDoors("Vehicle::isDoorClear 0x30a731").isDoorClear(v, left);
    }
    std::array<float, 3> doorFront(RetailPlayerObjectWord v, RetailPlayerDoor door) override {
        return moveToDoors("ISceneNode::getAbsoluteTransformation (door dummy vt+0x38)").doorFront(v, door);
    }
    void raiseNpcVehicleEvent(std::int32_t id, RetailPlayerObjectWord v) override { h.raiseNpcVehicleEvent(id, v); }
    bool vehicleIsDead(RetailPlayerObjectWord v) override { return h.vehicleIsDead(v); }
    void stop() override { p.stop(); } // vt+0xc PlayerTest::Stop on this Player
    void setDestination(const std::array<float, 3> &destination) override {
        p.movementState().destinationCm = destination; // Character destination (PlayerTest +0x60)
    }
    std::array<float, 3> adjustedDestination() override { return p.movementState().adjustedDestinationCm; }
    bool orientTowards(const std::array<float, 3> &direction) override { return h.orientTowards(direction); }
};

// ---- the OG-018 direct controller's live reads, answered by this Character -------------------
struct RetailPlayerObject::ControllerHost final : RetailDirectPlayerHost {
    RetailPlayerObject &p;
    explicit ControllerHost(RetailPlayerObject &player) : p(player) {}
    std::int32_t animationContext() override { return p.animationContext(); }
    std::int32_t weaponType() override {
        auto *w = p.getWeapon();
        if (!w)
            nullDereference("getWeapon()->getWeaponType");
        return w->weaponType();
    }
    bool weaponTwoHanded() override {
        auto *w = p.currentWeapon();
        if (!w)
            nullDereference("getWeapon()->isTwoHanded");
        return w->isTwoHanded();
    }
    bool isDead() override { return p.isDead(); }
    bool isDown() override { return p.isDown(); }
    bool hasVehicle() override { return static_cast<bool>(p.car.vehicle); }
    RetailHeightPoint positionCm() override { return p.getPosition(); }
    void turnToward(const RetailHeightPoint &point) override { p.turnToward(point); }
    void selectAnimation(const RetailAnimationRequest &r) override {
        p.setAnimation(r.animation, r.speed, r.loop, r.rootMotion, r.directionalMotion);
    }
    void checkWeaponReload() override {
        p.note("Character::checkForWeaponReload");
        p.checkForWeaponReload();
    }
    void clearTarget() override { p.setPlayerTarget(nullptr, false); } // _SetTarget(0, false)
    void setAnimatedRootTranslation(const RetailHeightPoint &) override {
        throw std::logic_error("The Player's animation step is Character::updateAnimation (host).");
    }
};

// ---- PlayerTest(b2World*) 0x303701 ----------------------------------------------------------
RetailPlayerObject::RetailPlayerObject(RetailPlayerWorld &world, b2World &box2d)
    : RetailCharacter(world.character), owners(world), host(world.host), contextWord(world.context),
      car(RetailPlayerCharacterWords{movementState().movementFlags, movementState().animation.animation,
                                     movementState().animation.nextAnimation, movementState().animation.rate,
                                     exitPendingWord()}),
      carHost(std::make_unique<CarHost>(*this, world.host)),
      controllerHost(std::make_unique<ControllerHost>(*this)) {
    car.script = &script;
    car.combatCases = carHost.get();
    // unknown308..unknown424 = 0 / false, vehicleVisibleInCinematic = true (the members' values);
    // cash = 10000; contextWord = -1; contextRecords, photoTargets, inactiveContextNodes and
    // contextValues are zero / empty.
    weaponWords.cash = 10000;
    contextWord = -1;
    owners.owner.passesNpcs = false; // OG-742: the owner state outlives the Player
    // s_player = this: RetailCharacterHost::player() must answer this object from here on.
    auto &m = movementState();
    m.movementFlags = retailPlayerMovementMode(m.movementFlags, 1);
    m.animation.animation = 999999;
    unknown332 = 0;
    adoptCharacterPhysics(host.createPhysicAttributes(owners.owner)); // new PhysicAttributes(1, 0)
    setPlayerTarget(nullptr, false);                                  // _SetTarget(0, false)
    auto *physics = characterPhysics();
    if (!physics || &physics->actor().physicsWorld() != &box2d)
        throw std::invalid_argument("PlayerTest PhysicAttributes must use the constructor's b2World.");
    // CreateBody (zero position, no damping, not a bullet), circle radius 0.5 density 1 friction 0.3,
    // filter category 2 / mask 0xffff / group index+1 (collisionFilter), SetMassFromShapes.
    physics->actor().initialize({0, 0, 0}, std::nullopt, &owners.owner);
    auto *b = physics->actor().body();
    b->AllowSleeping(true); // bodyDef.allowSleep = true
    b2MassData mass;
    mass.I = b->GetInertia();
    mass.center = b->GetLocalCenter();
    mass.mass = 0.01f;
    b->SetMass(&mass);
    physicsWorld = &box2d;
    unknown388 = static_cast<std::uint32_t>(host.realTime());
    setMaxHealth(300);
    setHealth(300);
    setFlags(3);            // unknown4 = 3
    storeObjectType(254);   // objectType = 254
    world.character.level.tables.category[254] = 8; // LevelObject::s_type[254] = 8
    world.factions.init();  // Factions::init 0x2fbf79
    controller = std::make_unique<RetailDirectPlayerController>(box2d, physics->actor(), owners.owner, m,
                                                                *controllerHost, &owners.owner);
}

RetailPlayerObject::~RetailPlayerObject() = default;

// ---- helpers --------------------------------------------------------------------------------
RetailActorScene &RetailPlayerObject::scene() const {
    if (!sceneNode())
        nullDereference("sceneNode");
    return *sceneNode();
}
RetailActorSceneNode &RetailPlayerObject::requireShadowNode() const {
    if (!shadowNode())
        nullDereference("shadowNode");
    return *shadowNode();
}
b2Body &RetailPlayerObject::body() const {
    auto *p = characterPhysics();
    if (!p || !p->actor().body())
        nullDereference("collisionBody");
    return *p->actor().body();
}
std::int32_t RetailPlayerObject::materialBuffer() const {
    auto *p = characterPhysics();
    if (!p)
        nullDereference("physicAttributes->info");
    return std::int32_t(p->selectedBuffer());
}
std::shared_ptr<RetailLevelObject> RetailPlayerObject::targetObject() const {
    auto entity = const_cast<RetailPlayerObject *>(this)->target().entity();
    if (!entity)
        return nullptr;
    auto object = std::dynamic_pointer_cast<RetailLevelObject>(entity);
    if (!object)
        throw std::logic_error("Player target is not a LevelObject.");
    return object;
}
RetailWeaponState *RetailPlayerObject::currentWeapon() { return owners.weapons.getCurrentWeapon(); }
RetailWeapon *RetailPlayerObject::getWeapon() {
    // Application::GetWeaponManager()->getCurrentWeapon().
    auto *w = currentWeapon();
    return w ? &w->weapon() : nullptr;
}

std::int32_t RetailPlayerObject::npcCategory428() {
    throw std::logic_error("NPC word 428 read on the Player.");
}
void RetailPlayerObject::setNpcHitByCar(bool) { throw std::logic_error("NPC::setHitByCar on the Player."); }

// ---- small PlayerTest functions -------------------------------------------------------------
std::int32_t RetailPlayerObject::getAmbientSound() const {
    switch (contextWord) {
    case 0: return 101;
    case 1: return 100;
    default: return -1;
    }
}
void RetailPlayerObject::clearPhotoTargets() { photoTargets.clear(); } // 0x301061
RetailActorSceneNode *RetailPlayerObject::skinMeshNode() const {
    // Character +172 (Character::getSkinMesh 0x2f1485): the bound AnimationInfo's FindAMesh node. The binding's
    // mesh is RetailActorAnimationSceneHost::findMesh's RetailActorSceneNode (as NPC::grabSceneNode's +172).
    const auto *binding = animationBinding();
    return binding ? static_cast<RetailActorSceneNode *>(const_cast<void *>(binding->meshInstance())) : nullptr;
}
void RetailPlayerObject::hideMesh() {
    movementState().movementFlags |= 0x800u;
    requireShadowNode().setVisible(false);
}
void RetailPlayerObject::showMesh() {
    movementState().movementFlags &= ~0x800u;
    requireShadowNode().setVisible(true);
}
void RetailPlayerObject::playCurAnimFromStart() { movementState().animation.cursor = 0.f; }
void RetailPlayerObject::setAnim(std::int32_t id, bool loop, bool force, bool mirror, float speed) {
    // OG-643: PlayerTest::setAnim 0x3018d1, the one body over the clock's root cache.
    retailPlayerSetAnim(
        id, loop, force, mirror, speed,
        [this](std::int32_t clip, float rate, bool loops, bool rootMotion, bool directional) {
            return setAnimation(clip, rate, loops, rootMotion, directional);
        },
        [this]() -> std::optional<std::array<float, 3>> {
            if (!hasAnimationBinding())
                return std::nullopt;
            return host.rootBonePosition();
        },
        movementState().animation.cachedRoot);
}
void RetailPlayerObject::setSpeedFromBody() {
    const auto v = body().GetLinearVelocity();
    speed = std::sqrt(v.x * v.x + v.y * v.y); // sqrtf(x*x + y*y)
}
// OG-545: one body, RetailPlayer::stopMoving over this Character's words (car.flags240 is movementFlags; the CarHost's
// setAnim / specificAnimation are this Player's setAnim / getSpecificAnimation).
void RetailPlayerObject::stopMoving(bool fast) { car.stopMoving(*carHost, fast); }
void RetailPlayerObject::startDriving() { car.startDriving(*carHost); }
void RetailPlayerObject::stopDriving(std::int32_t state, bool left) {
    if (!car.vehicle)
        releaseThrownDriver(); // OG-708: the interaction ends here (RetailPlayer::stopDriving)
    car.stopDriving(*carHost, state, left);
}
void RetailPlayerObject::initDriving(bool value) { car.initDriving(*carHost, value); }
void RetailPlayerObject::alignRotationToSceneUp() {
    const auto &matrix = scene().root().absolute();
    const auto rotation = retailSceneRotationFromTo({0.f, 0.f, 1.f}, {matrix[8], matrix[9], matrix[10]});
    setRotation(retailActorQuaternionMultiply(rotation, scene().root().rotation()));
}
void RetailPlayerObject::finishedStopDriving() {
    releaseThrownDriver();
    car.finishedStopDriving(*carHost);
}
void RetailPlayerObject::teleportTo(const RetailPlayerTeleportTarget &destination) {
    car.teleportTo(*carHost, destination);
}

// ---- Respawn 0x3049e5 (OG-275) ----------------------------------------------------------------
void RetailPlayerObject::respawn(RetailPlayerRespawnHost &world) {
    host.raisePlayerEvent(11); // EventManager::raise(EvPlayer(22, 11)) 0x304a1c
    movementState().movementFlags = 0; // +0xf0
    unknown424 = false;                // strb 0, +0x1a8
    hitLockHeld = false;               // OG-701: the unlock below (0x304b94) releases a hit's lock too
    note("PlayerTest::_SetTarget(0,0)");
    setPlayerTarget(nullptr, false);
    host.processWantedLevel(); // WantedLevelManager::getInstance()->+8 = 0; _processWantedLevel 0x342e05
    setHealth(getMaxHealth()); // +0xe0 = vt+0x4c (Character::getMaxHealth 0x2f146d)
    if (car.vehicle) {         // Character +188 (the field, not getVehicle)
        car.door = RetailPlayerDoor::none; // +324
        host.exitCar(true);                // CControlManager::exitCar 0x32d501
        note("PlayerTest::setVehicle(0)");
        setVehicleWord({});                // vt+0x10 PlayerTest::setVehicle 0x301f01 (NULL: the store only)
        lastUsedVehicle.reset();           // +316 = 0
        car.carState = RetailPlayerCarState::none; // +372
        note("PlayerTest::ResetPlayerTest(0)");
        car.resetPlayerTest(*carHost);     // 0x3013bd (its bool argument is unused)
        // SoundManager::getInstance; +140 = 1; playEx(GetPlayer()->getAmbientSound(), NULL, true, 1.0f, 0,
        // true, 1.0f, NULL); +140 = 0 (GetPlayer is this Player).
        host.playSound(getAmbientSound(), true);
    }
    // GameObjectManager::s_gom->getObjectList(2)->GetFirst() and the +0xc chain: the nearest metatype-125
    // object. The squared distance is computed in this order: dx*dx + dy*dy, then + dz*dz.
    auto *gom = world.gameObjectLists();
    if (!gom)
        nullDereference("GameObjectManager::s_gom->getObjectList(2) (before GameObjectManager::Setup)");
    RetailLevelObject *nearest = nullptr;
    float best = -1.f;
    for (auto *entry = gom->first(2); entry; entry = entry->next()) {
        if (entry->metatype() != 125) // LevelObject::GetMetatype 0x316a51
            continue;
        auto *object = dynamic_cast<RetailLevelObject *>(entry);
        if (!object)
            throw std::logic_error("GameObjectManager list 2 holds an object that is not a LevelObject.");
        const auto self = getPosition();          // vt+0x30 on this Player (+4)
        const auto other = object->getPosition(); // vt+0x30 on the object
        const float dx = self[0] - other[0], dy = self[1] - other[1], dz = self[2] - other[2];
        const float xy = dx * dx + dy * dy;
        const float distance = xy + dz * dz;
        if (!nearest || distance < best) { // __aeabi_fcmplt: a NaN never replaces
            nearest = object;
            best = distance;
        }
    }
    if (nearest)
        teleportTo(world.teleportTarget(*nearest)); // PlayerTest::teleportTo 0x304895
    carHost->showWeapon(true);                      // Weapon::show 0x3303d1 on getWeapon() (vt+0x20)
    note("PlayerTest::switchWeapon(1)");
    retailPlayerSwitchWeapon(weaponWords, world.playerWeapons(), owners.weapons, true); // 0x3016b5
    host.unlockControls();                          // CControlManager::unlock 0x32d445
    note("PlayerTest::clearPhotoTargets");
    clearPhotoTargets(); // bl PlayerTest::clearPhotoTargets 0x301061 (0x304b9c, r0 = this)
    note("Factions::init");
    owners.factions.init(); // Factions::init 0x2fbf79
    // OG-643: 0x304bbc..0x304bd6, the one body (vt+0xa0 Character::setAnimation 0x2f1d91; +0xf8 is Character +244).
    retailPlayerRespawnAnimation(
        [this](std::int32_t id, float rate, bool loop, bool rootMotion, bool directional) {
            note("Character::setAnimation(" + std::to_string(id) + ",3f800000,0,0,0)");
            return setAnimation(id, rate, loop, rootMotion, directional);
        },
        nextAnimationWord());
}

// OG-603: PlayerTest::moveTo 0x302361, the one body (RetailPlayer::moveTo) over this Player, with `doors` bound
// to the CarHost's three door reads while it runs (also when it throws).
bool RetailPlayerObject::moveToVehicle(RetailPlayerObjectWord vehicle, RetailPlayerMoveToDoors &doors) {
    struct Binding {
        CarHost &host;
        RetailPlayerMoveToDoors *previous;
        ~Binding() { host.doors = previous; }
    } binding{*carHost, carHost->doors};
    carHost->doors = &doors;
    return car.moveTo(*carHost, vehicle);
}
// OG-603: PlayerTest::Update 0x3052cc..0x305354, the one block (RetailPlayer::updateMoveTo) over this Player.
void RetailPlayerObject::updateMoveTo() { car.updateMoveTo(*carHost); }
void RetailPlayerObject::onTargetCancelled() {
    // PlayerTest::onTargetCancelled 0x301569: RetailPlayer::onTargetCancelled over this Player's words (one body);
    // its Stop is this Player's stop() and +368 the Player's script word (car.script == &script).
    car.onTargetCancelled(*carHost);
}
void RetailPlayerObject::setClosestShop(RetailPlayerShop *shop) {
    if (closestShop && closestShop != shop)
        closestShop->trigger(false);
    closestShop = shop;
}
bool RetailPlayerObject::isFacingTarget() {
    auto t = targetObject();
    if (!t)
        nullDereference("_GetTarget()->GetPosition");
    auto direction = sub(t->getPosition(), getPosition());
    direction[2] = 0.f;
    direction = retailSceneNormalizeVector(direction);
    auto front = getFront();
    front[2] = 0.f;
    front = retailSceneNormalizeVector(front);
    return front[0] * direction[0] + front[1] * direction[1] + front[2] * direction[2] > 0.9f;
}

void RetailPlayerObject::switchAnimCombatCase(std::int32_t animation) {
    // OG-643: the one body of the two case groups (PlayerTest.cpp:791-810).
    retailPlayerSwitchAnimToIdle(
        animation, car.combatMode, targetLocked, [this](std::int32_t request) { return getSpecificAnimation(request); },
        [this](std::int32_t id, float rate, bool loop, bool rootMotion, bool directional) {
            return setAnimation(id, rate, loop, rootMotion, directional);
        },
        [this](float speed) { host.ready(speed); });
}

// ---- virtual slots --------------------------------------------------------------------------
void RetailPlayerObject::stop() {
    // PlayerTest::Stop 0x301a3d: Character::Stop, vehicle->Stop, body velocity 0, _SetTarget(0, false).
    retailCharacterStop(
        movementState().movementFlags, [this](std::int32_t request) { return getSpecificAnimation(request); },
        [this](std::int32_t id, float rate, bool loop, bool rootMotion, bool directional) {
            return setAnimation(id, rate, loop, rootMotion, directional);
        });
    if (car.vehicle) // 0x301a4a
        host.vehicleStop(car.vehicle);
    body().SetLinearVelocity(b2Vec2(0.f, 0.f));
    body().SetAngularVelocity(0.f);
    setPlayerTarget(nullptr, false);
}
void RetailPlayerObject::walkToLocation(const Point &point) {
    // PlayerTest::walkToLocation 0x301535 through the composed controller (Character body 0x2f400d).
    controller->walkTo(point);
}
void RetailPlayerObject::runToLocation(const Point &point) { controller->runTo(point); }

void RetailPlayerObject::clean() {
    // Character::clean 0x2f3039: its direct +188 store is, for the Player, the name store.
    RetailCharacter::clean();
    car.vehicle.reset();
}

RetailPlayerObjectWord RetailPlayerObject::getVehicleWord() const {
    if (host.isInCinematic() && !car.vehicleVisibleInCinematic && !host.areBlockingCommandsSkipped())
        return {};
    return car.vehicle;
}
std::shared_ptr<RetailCharacterVehicle> RetailPlayerObject::getVehicle() {
    const auto word = getVehicleWord();
    return word ? host.vehicleObject(word) : nullptr;
}
void RetailPlayerObject::setVehicle(std::shared_ptr<RetailCharacterVehicle> value) {
    setVehicleWord(host.vehicleWord(value.get())); // vehicleWord(NULL) is the empty word
}
void RetailPlayerObject::setVehicleWord(RetailPlayerObjectWord value) {
    car.vehicle = value; // Character::setVehicle: the +188 store
    if (!value)
        return;
    if (lastUsedVehicle != value)
        host.retypeUsedVehicle(value);
    setLastUsedVehicle(value);
}
void RetailPlayerObject::setLastUsedVehicle(RetailPlayerObjectWord value) {
    if (lastUsedVehicle)
        host.releaseRentedVehicle(lastUsedVehicle);
    lastUsedVehicle = value;
}
void RetailPlayerObject::applyDamage(std::int32_t amount, RetailLevelObject *source, bool bypassArmor) {
    host.exitSniping(!host.isInCinematic());
    if (damageDisabled)
        return;
    if (!(movementState().movementFlags & 0x400u) || !car.vehicle) {
        if (contextWord < 0 || contextWord > 1)
            throw std::out_of_range("contextValues[context] outside the two contexts.");
        auto &armor = contextArmor[std::size_t(contextWord)];
        const auto previous = armor;
        if (previous > 0 && !bypassArmor) {
            armor = previous - amount;
            amount -= previous;
            if (amount < 0)
                amount = 0;
        }
        setHealth(healthField() - amount);
    } else {
        host.vehicleApplyDamage(car.vehicle, amount, source, bypassArmor);
        host.recordDamage(amount);
    }
}

// ---- updateAnim 0x303fe9 --------------------------------------------------------------------
void RetailPlayerObject::updateAnim(float elapsed) {
    if (currentAnimationId() != -1 && hasAnimationBinding()) {
        if (host.updateAnimation(elapsed))
            car.switchAnim(*carHost);
    }
    if (materialBuffer() == owners.globals.materialTypes->cliff()) {
        const auto &normal = characterPhysics()->actor().heightController().state(0).normal; // PhysicInfo +48
        const float pushX = normal[0], pushY = normal[1];
        auto &b = body();
        const auto v = b.GetLinearVelocity();
        b.SetLinearVelocity(b2Vec2(v.x + pushX * 5.f, v.y + pushY * 5.f));
    }
}

// ---- move 0x3026b9 --------------------------------------------------------------------------
// OG-643: retailPlayerMove (retail_player.cpp, CityRender's too) over this Player's words.
struct RetailPlayerObject::MoveHost final : RetailPlayerMoveHost {
    RetailPlayerObject &p;
    explicit MoveHost(RetailPlayerObject &player) : p(player) {}
    std::int32_t currentAnimation() override { return p.currentAnimationId(); }
    std::int32_t carState() override { return p.car.carState; }
    std::int32_t speedMultiplier() override { return p.movementState().animation.speedMultiplier; }
    void setAnimationRate(float rate) override { p.movementState().animation.rate = rate; }
    bool groundIsWater() override { return p.materialBuffer() == p.owners.globals.materialTypes->water(); }
    bool weaponIsRocket() override {
        auto *weapon = p.getWeapon();
        return weapon && weapon->weaponType() == 7;
    }
    bool targetLocked() override { return p.targetLocked; }
    std::optional<Vector> targetPosition() override {
        const auto target = p.targetObject();
        return target ? std::optional<Vector>(target->getPosition()) : std::nullopt;
    }
    Vector position() override { return p.getPosition(); }
    Vector moveBasis() override {
        // 0x302a4c..0x302ab6: the camera is read with a target too, then replaced.
        const auto fromCamera = sub(p.getPosition(), p.host.cameraPosition());
        const auto target = p.targetObject();
        return target ? sub(target->getPosition(), p.getPosition()) : fromCamera;
    }
    Vector front() override { return p.getFront(); }
    Vector right() override { return p.getRight(); }
    void turnNode(float radians) override {
        auto &node = p.scene().root();
        node.setRotation(retailActorQuaternionMultiply(node.rotation(), retailSceneYawQuaternion(radians)));
    }
    Vector turnedFront(float radians) override {
        return retailVehicleRotate(retailSceneYawQuaternion(radians), p.RetailLevelObject::getFront()); // 0x302b46
    }
    Vector normalize(const Vector &vector) override { return retailSceneNormalizeVector(vector); }
    std::int32_t specificAnimation(std::int32_t request) override { return p.getSpecificAnimation(request); }
    void setAnim(std::int32_t id, bool loop, bool rootMotion, bool mirror, float speed) override {
        p.setAnim(id, loop, rootMotion, mirror, speed);
    }
    void playCurAnimFromStart() override { p.playCurAnimFromStart(); }
    std::uint32_t &flags240() override { return p.movementState().movementFlags; }
    float &unknown308() override { return p.unknown308; }
    float unknown336() override { return p.unknown336; }
    Vector &cameraOffset() override { return p.cameraOffset; }
    Vector &facing() override { return p.facing; }
    bool &unknown357() override { return p.unknown357; }
};
void RetailPlayerObject::move(float direction, float magnitude) {
    MoveHost moveHost(*this);
    retailPlayerMove(moveHost, direction, magnitude);
}

// ---- UpdateSceneNode 0x302685 ---------------------------------------------------------------
void RetailPlayerObject::updateSceneNode() {
    if (targetObject())
        isFacingTarget(); // result unused
    // Character::updatePosition(GetRotation()) 0x2f42cd.
    auto *physics = characterPhysics();
    if (!physics)
        nullDereference("getPhysicAttributes()->info");
    const auto rotation = scene().root().rotation();
    updateRetailActorPosition(scene().root(), requireShadowNode(), physics->actor().body(), floor,
                              physics->actor().heightController().state(0), rotation);
}

// ---- _SetTarget 0x301261 (OG-170) -------------------------------------------------------------
void RetailPlayerObject::setPlayerTarget(const std::shared_ptr<RetailLevelObject> &replacement, bool changeCamera) {
    // The lock bytes +353 / +354 / +355; the PlayerTest ctor stores false in all three before
    // its _SetTarget(0, false) call.
    RetailPlayerTargetBytes bytes{std::uint8_t(lockRequested), std::uint8_t(targetLocked),
                                  std::uint8_t(lockUpdatePending)};
    setRetailPlayerTarget(target(), replacement, changeCamera, movementState().movementFlags, bytes,
                          host.targetWorld());
    lockRequested = bytes.byte353.value_or(0) != 0;
    targetLocked = bytes.byte354.value_or(0) != 0;
    lockUpdatePending = bytes.byte355.value_or(0) != 0;
}

// ---- switchContext's new-scene preparation (0x301b5e..0x301c0a, OG-170) -----------------------
void RetailPlayerObject::prepareContextScene(RetailActorScene &constructed) {
    auto &root = constructed.root();
    setRetailActorMaterialFlag(root, 16, true);              // GS3DStuff::SetMaterialFlag 0x2dc0ed
    setRetailActorMaterialFlag(root, 2, true);
    setRetailActorMaterialFlag(root, 4, true);
    host.setContextMaterialFiltering(constructed, false, true); // SetMaterialFiltering 0x2dc4a9
    // GS3DStuff::SetColor 0x2ded05: SColor(255, 63, 63, 63) Color3, white Color0 / Color1,
    // SColor(255, 229, 229, 229) Color2.
    setRetailActorColor(root, 0xff3f3f3fu, 3);
    setRetailActorColor(root, 0xffffffffu, 0);
    setRetailActorColor(root, 0xffffffffu, 1);
    setRetailActorColor(root, 0xffe5e5e5u, 2);
    host.setContextCulling(constructed, 2);                   // SetCulling 0x2dc079
    retailCleanNode(&constructed);                            // CleanNode 0x2dc2cd
}

// ---- switchContext 0x301a75 -----------------------------------------------------------------
void RetailPlayerObject::switchContext(std::int32_t next, bool save) {
    const auto previous = contextWord;
    if (previous == next)
        return;
    host.freezeRunningScripts(previous);
    contextWord = next;
    host.unlockFrozenScripts();
    std::array<float, 3> position{0.f, 0.f, 0.f};
    RetailSceneQuaternion rotation{0.f, 0.f, 0.f, 1.f};
    if (sceneNode()) {
        position = sceneNode()->root().position();
        rotation = sceneNode()->root().rotation();
    }
    host.resetWantedLevel();
    const bool known = next == 0 || next == 1;
    if (!known || !contextNodes[std::size_t(next)]) {
        const char *filename = next == 1 ? "./char_pthug_jail.bdae" : next == 0 ? "./char_pthug.bdae" : nullptr;
        auto constructed = host.constructContextScene(filename);
        if (!constructed)
            nullDereference("constructScene result");
        if (!known)
            throw std::out_of_range("inactiveContextNodes[context] outside the two contexts.");
        storeSceneNode(constructed);
        contextNodes[std::size_t(next)] = constructed;
        const auto animation = host.bindContextAnimation(*constructed, "Bip01-node");
        if (!animation.binding || !animation.shadow)
            throw std::logic_error("bindAnimation produced no animator binding.");
        attachAnimation(*animation.binding, *animation.shadow);
        contextAnimations[std::size_t(next)] = animation;
        prepareContextScene(*constructed);
        world().graph.attachActor(constructed); // root->addChild(sceneNode)
    } else {
        storeSceneNode(contextNodes[std::size_t(next)]);
        const auto &animation = contextAnimations[std::size_t(next)];
        attachAnimation(*animation.binding, *animation.shadow);
    }
    scene().root().setRotation(rotation);
    scene().root().setPosition(position);
    host.bindBodyUserData(scene());
    facing = getFront();
    setAnimation(165, 1.f, false, false, false);
    note("Character::resetCollisions");
    resetCollisions();
    host.hudSwitchWeapon(0);
    host.hudShowCash(contextWord == 0);
    host.updateContextSky(contextWord == 1);
    host.setMap(contextWord == 1 ? 1 : 0);
    host.retroEffect(contextWord == 1);
    if (save && previous != -1)
        host.sampleAndSave();
}

// ---- OG-701: the lock of a hit by a car --------------------------------------------------------
void RetailPlayerObject::clearPlayerHitByCar() {
    lastHitVehicleWord() = nullptr;
    hitByCar384 = hitLockHeld = false;
}
// A deliberate deviation. ContactListener::Add locks the controls and hitByCar plays 17..21; that clip's end leads to the
// get-up 164, whose end is the only unlock. When the hit finds an uninterruptible clip (the get-up of a jump out of a
// car), 17..21 waits as the next clip, and switchAnim 0x303bd2 plays a next clip as a loop, which any clip may replace.
// The walk to a car (PlayerTest::moveTo, setAnim(188)) does, so no get-up follows. The original stays locked until the walk
// ends in the seat (case 5, 0x304288), and for good when it does not (onTargetCancelled 0x301568 has no unlock).
// Here the end of the get-up runs as soon as none of its clips plays or waits. A car interaction (+372) and a cinematic
// hold the same lock and release it themselves, and a dead Player's lock goes with the failure.
void RetailPlayerObject::releaseLostHitLock() {
    const auto hitClip = [](std::int32_t id) { return (id >= 17 && id <= 21) || id == 164; };
    if (!hitLockHeld || healthField() <= 0 || car.carState != RetailPlayerCarState::none || host.isInCinematic() ||
        hitClip(currentAnimationId()) || hitClip(nextAnimationWord()))
        return;
    movementState().movementFlags &= ~0x80000000u;
    clearPlayerHitByCar();
    host.unlockControls();
}

// OG-708, a deliberate deviation: the Player who throws a driver out leaves him in Vehicle +696 until he sits there himself
// (case 5's Vehicle::setDriver). When the interaction ends before that (a checkpoint's Stop or a cutscene took his clip, or he
// died), the car keeps a driver who has left it, and the next theft dereferences his NULL +188 (Vehicle::initializeDriver
// 0x30a8de, positionInVehicle 0x2f4a79). He goes now, as Character::throwOutDriver 0x2f4dca and ejectFromVehicle 0x2f4e78 do.
void RetailPlayerObject::releaseThrownDriver() {
    using namespace RetailPlayerCarState;
    const auto state = car.carState;
    if ((state != enter && state != entering && state != entered && state != throwingDriver) || !script.nearVehicle ||
        !carHost->vehicleFields(script.nearVehicle).driver)
        return;
    const auto seat = host.vehicleObject(script.nearVehicle);
    auto *driver = dynamic_cast<RetailCharacter *>(seat->driver());
    if (!driver || driver == this)
        return;
    const auto clip = driver->currentAnimationId();
    // In 3 to 5 he may still sit (the door was open: case 1), or be thrown (32 / 30) or pushed out (7) behind the Player.
    if (state == throwingDriver || !driver->getVehicle() || clip == 32 || clip == 30 || clip == 7)
        seat->setDriver(nullptr);
}

// OG-701, a deliberate deviation: a car interaction (+372) that can never end is over, as if the Player had stopped driving
// (finishedStopDriving 0x301df9, whose unlock is the partner of the interaction's lock). It cannot end when
//  * the car is gone: Vehicle::disable 0x311082 (Script::rewind after a failure) clears +312 whatever +372 is, and
//    updateCarInteraction / switchAnim read it without a test;
//  * the driver left the car before case 12 reads him (the car exploded);
//  * a cutscene replaced the clip whose end is the next step (switchAnim 0x303bb9). While it runs, the clips are its own.
void RetailPlayerObject::endLostCarInteraction() {
    using namespace RetailPlayerCarState;
    const auto clip = [&](std::initializer_list<std::int32_t> ids) {
        return std::any_of(ids.begin(), ids.end(),
                           [&](std::int32_t id) { return currentAnimationId() == id || nextAnimationWord() == id; });
    };
    bool lost = false, clipLost = false;
    switch (car.carState) {
    case atDoor: case enter: case entered: lost = !script.nearVehicle; break;
    case openingDoor: lost = !script.nearVehicle; clipLost = !clip({22, 23}); break;
    case entering: lost = !script.nearVehicle; clipLost = !clip({9, 10, 11, 12, 1, 2, 3, 4}); break;
    case throwingDriver: lost = !script.nearVehicle; clipLost = !clip({26, 28, 1, 2, 3, 4}); break;
    case pullDriver: lost = !script.nearVehicle || !carHost->vehicleFields(script.nearVehicle).driver; break;
    case exitDoor: case jumpOut: case thrownOut: lost = !car.vehicle; break;
    default: break;
    }
    const bool alive = healthField() > 0;
    if (!lost && !(clipLost && alive && !host.isInCinematic()))
        return;
    movementState().movementFlags &= ~RetailPlayer::driverEjectFlag;
    releaseThrownDriver();
    if (!alive) { // the failure and Respawn take over: no unlock for a dying Player, and his death clip goes on
        car.carState = none;
        car.door = RetailPlayerDoor::none;
        return;
    }
    finishedStopDriving();
    // finishedStopDriving mobilizes only the car the Player sits in; the one he stood at (case 1 immobilized it) goes on.
    if (clipLost && script.nearVehicle && carHost->vehicleFields(script.nearVehicle).immobilized)
        carHost->mobilize(script.nearVehicle);
    if (!clipLost) { // the clip at the door goes too: its end (switchAnim) would read the car. -1 is always accepted
        setAnimation(-1, 1.f, false, false, false);
        setAnimation(getSpecificAnimation(165), 1.f, true, false, false);
    }
    note("Character::resetCollisions");
    resetCollisions();
}

// OG-742, a deliberate deviation (AI.md "OG-742"): an NPC who stands in the way of a scripted walk of a cinematic holds the
// Player there for good, and WaitForStop (5) waits with him. When the Player has moved less than 10 cm in 2 seconds of such
// a walk and an NPC is at his body, his body passes through NPCs until the walk is over.
void RetailPlayerObject::passBlockingNpcs(bool cinematic, std::int32_t elapsedMs) {
    const auto &m = movementState();
    auto &walk = watchedWalk;
    const bool walks = cinematic && (m.movementFlags & 0x8000u) && !(m.movementFlags & RetailPlayer::meshHiddenFlag);
    const b2Vec2 at = body().GetPosition();
    if (!walks || !walk.on || walk.destinationCm != m.destinationCm) { // the walk is over, begins or has a new destination
        setPassesNpcs(false);
        walk = {walks, m.destinationCm, at, 0};
        return;
    }
    if (owners.owner.passesNpcs)
        return;
    if ((at - walk.anchor).LengthSquared() >= 0.1f * 0.1f) {
        walk.anchor = at;
        walk.stillMs = 0;
        return;
    }
    walk.stillMs += std::clamp(elapsedMs, 0, 250); // one long frame is not a Player who stands still
    if (walk.stillMs < 2000)
        return;
    for (b2Shape *shape = body().GetShapeList(); shape; shape = shape->GetNext()) {
        b2AABB box;
        shape->ComputeAABB(&box, body().GetXForm());
        std::array<b2Shape *, b2_maxProxies> close;
        const auto count = physicsWorld->Query(box, close.data(), std::int32_t(close.size()));
        for (std::int32_t i = 0; i < count; ++i) {
            b2Body *other = close[std::size_t(i)]->GetBody();
            const auto *data = static_cast<const RetailPhysicsBodyData *>(other->GetUserData());
            if (other != &body() && data && data->owner && data->owner->levelCategory == 5)
                return setPassesNpcs(true);
        }
    }
}
void RetailPlayerObject::setPassesNpcs(bool passes) {
    if (owners.owner.passesNpcs == passes)
        return;
    owners.owner.passesNpcs = passes;
    for (b2Shape *shape = body().GetShapeList(); shape; shape = shape->GetNext())
        physicsWorld->Refilter(shape);
}

// ---- Update 0x304ec9 ------------------------------------------------------------------------
void RetailPlayerObject::update() {
    auto &m = movementState();
    // OG-721, a deliberate deviation (PLAYER.md "OG-721"): a turn that is still on when a scripted walk starts does not end
    // during the walk. The original (0x305460..0x30547c) ends it as soon as the walk's heading is within 8 degrees of the
    // turn's direction, and its clip 165 replaces the walk's: the Player stands with 0x8000 set and WaitForStop never ends.
    const auto scriptedWalk = [&] { return (m.movementFlags & 0x8000u) && (m.movementFlags & 0xfeu); };
    if (m.turning && turnToward(m.turnDirection, m.turnSpeed) && !scriptedWalk()) {
        setAnimation(getSpecificAnimation(165), 1.f, false, false, false);
        m.turning = false;
        m.turnDirection = {0.f, 0.f, 0.f};
    }
    const std::int32_t now = host.realTime();
    const std::int32_t previous = static_cast<std::int32_t>(unknown388);
    const bool cinematic = host.isInCinematic();
    if (!cinematic || (m.movementFlags & 0x1000u)) {
        note("Character::CheckDestination");
        checkDestination();
    } else {
        m.adjustedDestinationCm = m.destinationCm;
    }
    if (materialBuffer() == owners.character.globals.materialTypes->deathWater())
        setHealth(0);
    const auto has = [&](std::uint32_t mask) { return (m.movementFlags & mask) == mask; };
    bool checkWanted = false;
    // OG-700, a deliberate deviation: a dying Player whose death clip cannot end any more is dead. The clip can be replaced
    // (setAnimation(-1), any clip in a cinematic) or overwritten while it waits (setNextAnimation), and with the mesh
    // hidden (0x800, in a car) updateAnim does not run. Then the original never raises 0x4000: the Player stays at health
    // 0 without a failure (0x304f7e skips the block below).
    if (has(RetailPlayer::dyingFlag) && healthField() <= 0 &&
        (has(RetailPlayer::meshHiddenFlag) || (!RetailPlayer::isDeathClip(currentAnimationId()) &&
                                               !RetailPlayer::isDeathClip(nextAnimationWord()))))
        m.movementFlags = (m.movementFlags & ~RetailPlayer::dyingFlag) | RetailPlayer::deadFlag;
    if (!has(0x4000u)) {
        if (!(m.movementFlags & 0x2000u) && healthField() <= 0) {
            if (!(static_cast<std::uint32_t>(currentAnimationId()) - 17u <= 4u)) { // isInHitByCarAnimation
                die(!(((m.movementFlags & 0x400u) && getVehicle()) || hitByCar384));
                const auto choice = static_cast<std::int32_t>(host.lrand48()) % 2;
                if (choice == 0)
                    host.playSound(138, false);
                else if (choice == 1)
                    host.playSound(127, false);
            } else if (has(0x4000u)) {
                checkWanted = true;
            }
        }
    } else {
        checkWanted = true;
    }
    if (checkWanted && !has(0x2000u))
        host.processWantedLevel();
    body().SetAngularVelocity(0.f);
    if (m.movementFlags & 0x800u) {
        if (car.vehicle) { // Character +188 (the field, not getVehicle)
            if (scene().root().locallyVisible())
                scene().root().setVisible(false);
            if (requireShadowNode().locallyVisible())
                requireShadowNode().setVisible(false);
        }
    } else {
        note("Character::checkForWeaponReload");
        checkForWeaponReload();
        if (m.movementFlags & 0x8000u) {
            const auto adjusted = m.adjustedDestinationCm;
            note("Character::turnToward");
            turnToward(adjusted);
            m.animation.rootMotion = true; // animationFlag149
            auto position = getPosition();
            position[2] = m.destinationCm[2];
            const float dx = m.destinationCm[0] - position[0], dy = m.destinationCm[1] - position[1],
                        dz = m.destinationCm[2] - position[2];
            if (dx * dx + dy * dy + dz * dz < static_cast<float>(m.destinationLimitSquared)) {
                m.movementFlags &= ~0x8000u;
                stop();
                note("Character::startTurn");
                startTurn(8.f);
            }
        }
        unknown336 = static_cast<float>(static_cast<std::uint32_t>(host.realTime()) -
                                        static_cast<std::uint32_t>(unknown332)) / 1000.f;
        if (movementKeys[0] && unknown336 >= -0.001f)
            move(0.f, 1.f);
        if (movementKeys[1])
            move(1.5707964f, 1.f);
        if (movementKeys[2])
            move(3.1415927f, 1.f);
        if (movementKeys[3])
            move(-1.5707964f, 1.f);
        // OG-706, a deliberate deviation: a lock without a target is over. LevelObject::disable 0x316e81 clears the target
        // with the raw store and leaves +0x162 set; NPC::disable 0x2fecbe means to call _SetTarget(NULL, true) for that, but
        // compares the target after it was cleared. The original keeps the lock (0x3051f4 skips the block below), the lock
        // camera and combat mode, and attack 0x305a6c dereferences the target. The camera leaves only the lock's mode 1.
        if (targetLocked && !targetObject())
            setPlayerTarget(nullptr, false);
        if (targetLocked && targetObject()) {
            auto t = targetObject();
            if (t->isDead()) {
                host.onObjectKilled(t.get());
                setPlayerTarget(nullptr, !host.isInCinematic());
            } else if (t->sceneNode() && t->sceneNode()->root().locallyVisible()) {
                if (!(m.movementFlags & 0xfeu))
                    lockUpdatePending = host.orientTowards(sub(getPosition(), t->getPosition()));
            } else {
                setPlayerTarget(nullptr, !host.isInCinematic());
            }
            if (auto again = targetObject()) {
                const auto normal = retailSceneNormalizeVector(sub(again->getPosition(), getPosition()));
                const float dot = normal[0] * 0.f + normal[1] * 0.f + normal[2] * 1.f;
                if (std::fabs(dot) > std::cos(0.2617994f))
                    setPlayerTarget(nullptr, true);
            }
        }
        updateMoveTo(); // 0x3052cc..0x305354 (OG-603: RetailPlayer::updateMoveTo, the one block)
        endLostCarInteraction();
        car.update(*carHost); // +372 ? updateCarInteraction : (!+376 ? finishedStopDriving)
        if (!scene().root().locallyVisible())
            scene().root().setVisible(true);
        if (!requireShadowNode().locallyVisible())
            requireShadowNode().setVisible(true);
        // 0x305390 subs + __aeabi_i2f: the int32 difference wraps.
        updateAnim(static_cast<float>(
            static_cast<std::int32_t>(static_cast<std::uint32_t>(now) - static_cast<std::uint32_t>(previous))));
        // position = GetPosition(); shadowBaseHeight = GetHeight(GetPosition(), 0, false);
        // setPosition(x, y, shadowBaseHeight + unknown156); updateAbsolutePosition(false).
        auto *physics = characterPhysics();
        if (!physics)
            nullDereference("physicAttributes");
        if (observer) {
            const auto q = retailActorCachedPosition(scene().root());
            char text[96];
            std::uint32_t bits[3];
            for (int i = 0; i < 3; ++i)
                std::memcpy(&bits[i], &q[std::size_t(i)], 4);
            std::snprintf(text, sizeof text, "PhysicAttributes::GetHeight(%08x,%08x,%08x,0,0)", bits[0], bits[1], bits[2]);
            observer(text);
        }
        updateRetailActorFloor(floor, scene().root(), physics->actor().heightController(), m.animation);
        if (isCurrentAnimation(-1) && healthField() > 0)
            setAnimation(164, 1.f, false, false, false);
        releaseLostHitLock();
        if (exitPendingFlag() && !isCurrentAnimation(15) && !isCurrentAnimation(13) && !isCurrentAnimation(16) &&
            !isCurrentAnimation(14) && !isCurrentAnimation(30) && !isCurrentAnimation(31) &&
            !isCurrentAnimation(32) && !isCurrentAnimation(33) && !isCurrentAnimation(7) && !isCurrentAnimation(8)) {
            note("Character::resetCollisions");
            resetCollisions();
            setExitPending(false);
        }
        unknown332 = host.realTime();
    }
    host.controlsUpdate();
    if (flags() & 16u) {
        if (!car.vehicle)
            nullDereference("vehicle->GetSpeed");
        host.vehicleSpeed(car.vehicle);
    } else {
        setSpeedFromBody();
    }
    if (closestShop && !script.nearVehicle) {
        const auto radius = closestShop->radius();
        // 0x3055c8 muls + __aeabi_i2f: the int32 square wraps.
        const float radiusSquared = static_cast<float>(
            static_cast<std::int32_t>(static_cast<std::uint32_t>(radius) * static_cast<std::uint32_t>(radius)));
        const auto d = sub(closestShop->position(), getPosition());
        const float distance = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (radiusSquared > distance) {
            if (!host.hudIsNearShop())
                host.hudNearShop();
        } else if (host.hudIsNearShop()) {
            host.hudNotNearShop();
            closestShop = nullptr;
        }
    } else if (host.hudIsNearShop()) {
        host.hudNotNearShop();
        closestShop = nullptr;
    }
    passBlockingNpcs(cinematic, static_cast<std::int32_t>(static_cast<std::uint32_t>(now) - static_cast<std::uint32_t>(previous)));
    unknown388 = static_cast<std::uint32_t>(now);
}

std::uint8_t retailWorldLoadCreatePlayer(std::shared_ptr<RetailPlayerObject> &player, RetailPlayerWorld &world,
                                         b2World &box2d) {
    if (player)
        throw std::logic_error("GS3DStuff::load step 9 ran twice (the original leaks the first Player).");
    player = std::make_shared<RetailPlayerObject>(world, box2d);
    return player->cachedMetatype();
}

// ---- OG-255: the Player's object words ----------------------------------------------------------
RetailPlayerObjectWord RetailPlayerObjectWords::word(RetailLevelObject &object) {
    std::weak_ptr<RetailLevelObject> identity = object.weak_from_this();
    const auto sameOwner = [](const std::weak_ptr<RetailLevelObject> &a, const std::weak_ptr<RetailLevelObject> &b) {
        return !a.owner_before(b) && !b.owner_before(a);
    };
    if (sameOwner(identity, std::weak_ptr<RetailLevelObject>{}))
        throw std::logic_error("PlayerTest object word of a LevelObject no shared owner holds (the words follow the "
                               "GameObjectManager's / GS3DStuff's ownership).");
    for (const auto &entry : entries)
        if (entry.address == &object && sameOwner(entry.identity, identity))
            return RetailPlayerObjectWord(entry.id);
    // An object that died can never be answered again: its entry goes, so its word throws.
    entries.erase(std::remove_if(entries.begin(), entries.end(), [](const Entry &e) { return e.identity.expired(); }),
                  entries.end());
    entries.push_back(Entry{++next, &object, std::move(identity)});
    return RetailPlayerObjectWord(next);
}

RetailLevelObject *RetailPlayerObjectWords::object(RetailPlayerObjectWord word, const char *callee) const {
    if (!word)
        return nullptr;
    for (const auto &entry : entries) {
        if (entry.id != word.id())
            continue;
        const auto live = entry.identity.lock();
        if (!live)
            break;
        return live.get();
    }
    throw std::logic_error(std::string(callee) + ": PlayerTest object word " + std::to_string(word.id()) +
                           " names no live LevelObject (its object died or this Player never issued it; the "
                           "original pointer would dangle).");
}

bool RetailPlayerObjectWords::holds(RetailPlayerObjectWord word, const RetailLevelObject *object) const {
    if (!word || !object)
        return false;
    for (const auto &entry : entries)
        if (entry.id == word.id())
            return entry.address == object && !entry.identity.expired();
    return false;
}

bool RetailPlayerObjectWords::names(RetailPlayerObjectWord word, const RetailLevelObject &object) const {
    const std::weak_ptr<const RetailLevelObject> identity = object.weak_from_this();
    for (const auto &entry : entries)
        if (entry.id == word.id())
            return !entry.identity.owner_before(identity) && !identity.owner_before(entry.identity);
    return false;
}

RetailLevelObject &RetailPlayerObjectWords::require(RetailPlayerObjectWord word, const char *callee) const {
    if (!word)
        nullDereference(callee);
    return *object(word, callee);
}
