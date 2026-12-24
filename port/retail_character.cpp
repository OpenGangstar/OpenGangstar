#include "retail_character.h"

#include "retail_actor_animation_host.h"
#include "retail_actor_graph.h"
#include "retail_actor_scene.h"
#include "retail_player.h"
#include "retail_scene.h"
#include "retail_timeline.h"

#include <cmath>

#include <stdexcept>

// The live-host adapters through which the composed components call back into
// this Character. Each forwards to the Character's own (virtual) operation so
// that derived overrides and live state are observed exactly as the original
// virtual/direct calls observe them.
struct RetailCharacter::Adapters {
    struct Specific final : RetailSpecificAnimationHost {
        RetailCharacter &c;
        explicit Specific(RetailCharacter &o) : c(o) {}
        std::int32_t animationContext() override { return c.context212; }
        std::int32_t weaponType() override { return weapon().weaponType(); }
        bool weaponTwoHanded() override { return weapon().isTwoHanded(); }
        RetailWeapon &weapon() {
            // Original dereferences getWeapon() without a NULL check.
            auto *w = c.getWeapon();
            if (!w)
                throw std::runtime_error("Character::getSpecificAnimation requires a weapon (original NULL deref).");
            return *w;
        }
    } specific;
    struct Heading final : RetailActorHeadingHost {
        RetailCharacter &c;
        explicit Heading(RetailCharacter &o) : c(o) {}
        RetailActorHeadingPoint getPosition() override { return c.getPosition(); }
        RetailActorHeadingPoint getRight() override { return c.getRight(); }
        RetailActorHeadingPoint getFront() override { return c.getFront(); }
        // turnToward uses sceneNode getRotation/setRotation directly (vt+0xa8/
        // +0xac), not the virtual LevelObject::SetRotation, and no NULL check.
        RetailActorHeadingQuaternion getRotation() override { return node().rotation(); }
        void setRotation(const RetailActorHeadingQuaternion &q) override { node().setRotation(q); }
        RetailActorSceneNode &node() {
            if (!c.sceneNode())
                throw std::runtime_error("Character::turnToward requires its scene (original NULL deref).");
            return c.sceneNode()->root();
        }
    } heading;
    struct Reload final : RetailCharacterReloadHost {
        RetailCharacter &c;
        explicit Reload(RetailCharacter &o) : c(o) {}
        RetailWeapon *getWeapon() override { return c.getWeapon(); }
        std::int32_t levelCategory() override { return c.tableCategory(); }
        std::int32_t npcCategory428() override { return c.npcCategory428(); }
        void setAnimation(const RetailAnimationRequest &r) override {
            c.setAnimation(r.animation, r.speed, r.loop, r.rootMotion, r.directionalMotion);
        }
    } reload;
    struct Weapon final : RetailActorAnimationWeaponHost {
        RetailCharacter &c;
        explicit Weapon(RetailCharacter &o) : c(o) {}
        std::int32_t weaponType() override { return c.adapters->specific.weapon().weaponType(); }
        void reloadRocket() override { c.owners.host.reloadRocket(c.adapters->specific.weapon()); }
    } weapon;
    explicit Adapters(RetailCharacter &c) : specific(c), heading(c), reload(c), weapon(c) {}
};

RetailCharacterPhysics::RetailCharacterPhysics(RetailHeightTerrain &terrain, b2World &world,
                                               RetailPhysicsOwnerState &owner)
    : body(terrain, world, owner) {}

RetailCharacter::RetailCharacter(RetailCharacterWorld &world)
    : RetailLevelObject(world.level), owners(world), adapters(std::make_unique<Adapters>(*this)) {
    movement.destinationLimitSquared = 10000;
    movement.turnSpeed = 1.f;
    // The ctor's setAnimation(-1, 1, false, false, false): the original clear
    // branch (no binding exists yet; the clear needs none).
    RetailAnimationRequest clear{-1, 1.f, false, false, false};
    guardRetailAnimationSelection(movement.animation, clear, movement.movementFlags, false);
}

RetailCharacter::~RetailCharacter() {
    // D2 0x2f2af5 (Application/device/scene-manager lookups have no native effect).
    if (world().tables.poolId[cachedMetatype()] == RetailLevelObjectTables::noPool && shadow)
        world().graph.removeChild(shadow);
    if (bloodPuddle) {
        owners.globals.bloodPuddlePool = -1; // Original resets the GLOBAL pool id.
        bloodPuddle = nullptr;
    }
    // ~RetailLevelObject (LevelObject D2) runs next.
}

std::int32_t RetailCharacter::tableCategory() const { return world().tables.category[cachedMetatype()]; }
std::int32_t RetailCharacter::levelCategory() { return tableCategory(); }

RetailCharacterPhysics *RetailCharacter::characterPhysics() const {
    return dynamic_cast<RetailCharacterPhysics *>(physics());
}

RetailCharacterPhysics &RetailCharacter::requirePhysics() const {
    auto *p = characterPhysics();
    if (!p)
        throw std::runtime_error("Character requires its PhysicAttributes (original NULL deref).");
    return *p;
}

RetailActorSceneNode &RetailCharacter::requireShadow() const {
    if (!shadow)
        throw std::runtime_error("Character requires its bound shadow node (original NULL deref).");
    return *shadow;
}

void RetailCharacter::attachAnimation(RetailActorAnimationBinding &binding, RetailActorSceneNode &node) {
    if (binding.shadowInstance() != &node)
        throw std::invalid_argument("Character shadow must be the binding's actual shadow node.");
    animation = &binding;
    shadow = &node;
}

void RetailCharacter::detachAnimation() {
    animation = nullptr;
    shadow = nullptr;
}

void RetailCharacter::adoptCharacterPhysics(std::unique_ptr<RetailCharacterPhysics> value) {
    adoptPhysics(std::move(value));
}

void RetailCharacter::setFollowTarget(const std::shared_ptr<RetailLevelObject> &value) {
    follow = value;
    followKnown = bool(value);
}

std::shared_ptr<RetailLevelObject> RetailCharacter::followTarget() const {
    if (!followKnown)
        return nullptr;
    auto live = follow.lock();
    if (!live)
        throw std::runtime_error("Character follow target expired without its lifecycle clear.");
    return live;
}

// ---------------------------------------------------------------- simple slots
void RetailCharacter::setSpawnType(std::int32_t value) { spawnType = value; }
std::int32_t RetailCharacter::getSpawnType() {
    if (!spawnType)
        throw std::logic_error("Character spawnType (+268) read before any write (unwritten by the ctor).");
    return *spawnType;
}

bool RetailCharacter::isDead() { return (movement.movementFlags & 0x4000) || (movement.movementFlags & 0x2000); }

void RetailCharacter::setVehicle(std::shared_ptr<RetailCharacterVehicle> value) {
    vehicle = value;
    vehicleKnown = bool(value);
}

std::shared_ptr<RetailCharacterVehicle> RetailCharacter::getVehicle() {
    if (!vehicleKnown)
        return nullptr;
    auto live = vehicle.lock();
    if (!live)
        throw std::runtime_error("Character vehicle expired without its lifecycle clear.");
    return live;
}

void RetailCharacter::setTarget(const std::shared_ptr<RetailTargetEntity> &value) { commonTarget.setRaw(value); }

bool RetailCharacter::isPlayer() { return owners.host.player() == this; }
bool RetailCharacter::isDown() { return isCurrentAnimation(-1) || isCurrentAnimation(162); }
bool RetailCharacter::isDying() { return isCurrentAnimation(86) || isCurrentAnimation(175); }

std::int32_t RetailCharacter::getSpecificAnimation(std::int32_t request) {
    return retailCharacterSpecificAnimation(request, adapters->specific);
}

namespace {
// The interval source of setAnimation0x2f1d91: Character::s_timelineController.
// Resolved only on an accepted change (the clear, repeat, reject and defer
// paths never read it, as in the original).
struct CharacterIntervals final : RetailActorAnimationIntervals {
    const RetailCharacterGlobals &globals;
    const RetailActorAnimationBinding *binding;
    CharacterIntervals(const RetailCharacterGlobals &g, const RetailActorAnimationBinding *b) : globals(g), binding(b) {}
    std::array<std::int32_t, 2> clipInterval(std::int32_t id) const override {
        if (globals.animation)
            return RetailCharacterTimelineIntervals(*globals.animation).clipInterval(id);
        if (binding) {
            const auto &clip = binding->clips().at(id);
            return {clip.source->startMs, clip.source->endMs};
        }
        throw std::runtime_error("Character::setAnimation reads a NULL Character::s_timelineController "
                                 "(original NULL deref at 0x2f1dea): no timeline owner and no binding.");
    }
};
} // namespace

bool RetailCharacter::setAnimation(std::int32_t id, float speed, bool loop, bool rootMotion, bool directional) {
    // The original never consults this object's own animator: pooled NPCs
    // (no bindAnimation yet, NPC::init at world-load step 10) select through
    // the global timeline controller over their own clock and flags.
    const auto selection =
        selectRetailActorAnimation(movement.animation, movement.movementFlags, {id, speed, loop, rootMotion, directional},
                                   owners.host.inCinematic(), adapters->weapon, CharacterIntervals(owners.globals, animation));
    return selection == RetailAnimationSelection::accepted;
}

// Character::setAnimation(const char*, int, bool, bool, bool) 0x2f14f9 (OG-192):
// `ldr r0, [s_timelineController]; ldr r3, [r0]; ldr r3, [r3, #0x18]; blx r3` with r1 = name,
// __aeabi_i2f(speed), then `this->vt+0xa0(id, speed, loop, rootMotion, directional)`.
void RetailCharacter::setAnimationByName(const char *name, std::int32_t speed, bool loop, bool rootMotion,
                                         bool directional) {
    if (!owners.globals.animation)
        throw std::logic_error("Character::setAnimation(const char*): RetailCharacterGlobals::animation, the owner "
                               "of Character::s_timelineController, is unbound.");
    const auto &controller = owners.globals.animation->sharedTimeline();
    if (!controller)
        throw std::runtime_error("Character::setAnimation(const char*) reads a NULL Character::s_timelineController "
                                 "(original NULL dereference at 0x2f1522): no bindAnimation has retained a timeline.");
    if (!name)
        throw std::invalid_argument("CTimelineController::getClipIndex(NULL): the original strcmp dereferences it.");
    const auto id = controller->clipIndex(name);
    setAnimation(id, static_cast<float>(speed), loop, rootMotion, directional);
}

void RetailCharacter::goToIdle() {
    if (!isCurrentAnimation(getSpecificAnimation(165)))
        setAnimation(getSpecificAnimation(165), 1.f, true, false, false);
}

void RetailCharacter::turnToward(const RetailActorHeadingPoint &point) {
    retailActorTurnTowardPoint(adapters->heading, point);
}

bool RetailCharacter::turnToward(RetailActorHeadingPoint direction, float step) {
    return retailActorTurnTowardDirection(adapters->heading, direction, step);
}

void RetailCharacter::checkForWeaponReload() {
    checkRetailCharacterWeaponReload(adapters->reload, owners.ammo, owners.reloadSound);
}

void RetailCharacter::removeCollisions() {
    if (auto *p = characterPhysics())
        p->actor().removeCollisions();
}

void RetailCharacter::resetCollisions() {
    if (auto *p = characterPhysics())
        p->actor().resetCollisions();
}

void RetailCharacter::cleanPhysic() {
    // Original: delete body user data, DestroyBody, ~PhysicAttributes. The
    // native body is owned by the PhysicAttributes composition, whose
    // destruction destroys the actor body before the height bodies.
    releasePhysics();
}

void RetailCharacter::removeBloodPuddle() {
    if (!owners.globals.bloodOn || !bloodPuddle)
        return;
    bloodPuddle->root().setVisible(false);
    if (sceneNode())
        world().highlights.removeChild(*sceneNode(), *bloodPuddle); // ISceneNode::removeChild vt+0x70
    bloodPuddle = nullptr; // Not returned to its pool, as in the original.
}

// ---------------------------------------------------------------- lifecycle
void RetailCharacter::init() {
    currentHealth = maximumHealth;
    setFlags(flags() & ~std::uint32_t(0x10));
    movement.movementFlags = 0;
}

void RetailCharacter::clean() {
    // Two stores: 0, then (old & 4).
    const auto preserved = flags() & 4;
    setFlags(0);
    setFlags(preserved);
    follow.reset();
    followKnown = false;
    movement.turnDirection = {0, 0, 0};
    movement.turning = false;
    cleanPhysic();
    vehicle.reset(); // Direct field store, not virtual setVehicle.
    vehicleKnown = false;
    commonTarget.setRaw(nullptr);
    removeBloodPuddle();
}

void RetailCharacter::enable() {
    const bool wasEnabled = enabled();
    RetailLevelObject::enable();
    if (!wasEnabled) {
        setAnimation(-1, 1.f, false, false, false);
        init();
    }
}

void RetailCharacter::disable() {
    if (!enabled())
        return;
    RetailLevelObject::disable();
    clean();
}

void RetailCharacter::onSpawn() {
    if (world().tables.poolId[cachedMetatype()] != RetailLevelObjectTables::noPool && !sceneNode())
        grabSceneNode(0, nullptr);
    setAnimation(-1, 1.f, false, false, false);
    setFlags(flags() | 2);
    RetailLevelObject::onSpawn();
    if (!sceneNode())
        throw std::runtime_error("Character::OnSpawn requires a scene (original NULL deref at 0x2f2bfe).");
    sceneNode()->root().setVisible(true);
    requireShadow().setVisible(true);
    init();
}

void RetailCharacter::onDespawn() {
    RetailLevelObject::onDespawn();
    requirePhysics().resetPhysicInfo();
    setVehicle(nullptr);
    setFlags(flags() & ~std::uint32_t(2));
    if (!sceneNode())
        throw std::runtime_error("Character::OnDespawn requires a scene (original NULL deref).");
    sceneNode()->root().setVisible(false);
    requireShadow().setVisible(false);
    clean();
    if (world().tables.poolId[cachedMetatype()] != RetailLevelObjectTables::noPool)
        dropSceneNode();
}

void RetailCharacter::setPosition(const std::array<float, 3> &position) {
    RetailLevelObject::setPosition(position);
    // Body SetXForm(position/100, body angle) and refilter of every shape.
    if (auto *p = characterPhysics())
        p->actor().setBodyPositionAfterSceneUpdate(position);
}

void RetailCharacter::hide() {
    setFlags(flags() & ~std::uint32_t(2));
    if (sceneNode()) {
        sceneNode()->root().setVisible(false);
        requireShadow().setVisible(false);
    }
    if (isPlayer())
        return;
    if (lock().targets(*this))
        lock().setTarget(nullptr);
    // objectList->Remove(this) (list vt+0xc), which GOM::Remove0x314f15 forwards to.
    world().gom.remove(*this);
    world().gom.add(*this, 2);
}

// ---------------------------------------------------------------- Character::show 0x2f4659 (OG-349)
void RetailCharacter::show() {
    setFlags(flags() | std::uint32_t(2)); // 0x2f4666..0x2f4670 +4 |= 2
    if (sceneNode()) {                    // 0x2f4678: sceneNode (+16) vt+0x50 setVisible(true), then shadow (+176)
        sceneNode()->root().setVisible(true);
        requireShadow().setVisible(true);
    }
    if (isPlayer()) // 0x2f4692 Character::isPlayer 0x2f1999: the Player returns here
        return;
    // 0x2f469c: Character +188 read directly (not vt+0xbc getVehicle); NULL skips the seat placement.
    if (auto seat = vehicleFieldValue()) {
        setPosition(seat->getPosition()); // this vt+0x40 SetPosition(vehicle vt+0x30 GetPosition)
        // Vehicle sceneNode (+16) vt+0x38 copied (GOT +0x2974, EM4CONST_COPY), then GOT +0x33c8 / +0x4130
        // (0, 0, 0x3fc90fdb) / +0x4964: the initInVehicle / positionInVehicle seat rotation.
        const auto seatRotation = retailCharacterSeatRotation(seat->absoluteTransformation());
        if (!sceneNode()) // 0x2f4714 `ldr r0, [r7, #0x10]` vt+0xac with no NULL test
            throw std::runtime_error("Character::show 0x2f4659 requires its scene in a vehicle (original NULL deref).");
        sceneNode()->root().setRotation(seatRotation); // sceneNode vt+0xac
        const bool low = seat->isLowVehicle();          // 0x2f4722 Vehicle::isLowVehicle 0x308ef1: 111 / 11, else 118 / 21
        // 0x2f473c: Vehicle +696 == this selects the left door (+316, 0x2f4812), otherwise the right door (+320)
        // with GetRight negated (`adds rN, rN, #0x80000000`). Then door vt+0xb8, GetRight vt+0x38, GetFront vt+0x3c.
        const bool driving = seat->driver() == static_cast<RetailLevelObject *>(this);
        const auto door = driving ? seat->leftDoorAbsolutePosition() : seat->rightDoorAbsolutePosition();
        const auto right = seat->getRight();
        const auto front = seat->getFront();
        const auto point = retailCharacterSeatPosition(driving, low, door, right, front); // x and y only
        auto *body = requirePhysics().actor().body(); // collisionBody (+180), no NULL test
        if (!body)
            throw std::runtime_error("Character::show 0x2f4659 requires its collision body in a vehicle (original "
                                     "NULL deref).");
        body->SetXForm(b2Vec2(point[0] / 100.f, point[1] / 100.f), 0.f); // 0x2f47dc b2Body::SetXForm, no refilter
    }
    // 0x2f47e0: objectList (+32) vt+0xc Remove(this), then GameObjectManager::s_gom->Add(this, 0) 0x31502d.
    world().gom.remove(*this);
    world().gom.add(*this, 0);
}

// ---------------------------------------------------------------- Update 0x2f405d
void RetailCharacter::update(std::int32_t elapsed) {
    RetailLevelObject::update(elapsed);
    // PhysicAttributes+8 -> PhysicInfo[0] buffer id (uint16) vs the int constant.
    if (std::int32_t(requirePhysics().selectedBuffer()) == owners.globals.materialTypes->deathWater())
        currentHealth = 0;
    if (!(movement.movementFlags & 0x4000) && !(movement.movementFlags & 0x2000) && currentHealth <= 0)
        die(true);
    if (followKnown) {
        auto target = followTarget();
        if (isDead() || target->isDead()) {
            follow.reset();
            followKnown = false;
        } else if (!vehicleKnown) {
            bool playerDriving = false;
            auto *player = owners.host.player();
            if (player && static_cast<RetailLevelObject *>(player) == target.get()) {
                auto *again = owners.host.player();
                if (!again)
                    throw std::runtime_error("Player disappeared between GetPlayer calls.");
                playerDriving = (again->flags240() & 0x400) && again->getVehicle();
            }
            if (!playerDriving) {
                const auto position = getPosition();
                const auto other = target->getPosition();
                const float dx = position[0] - other[0], dy = position[1] - other[1], dz = position[2] - other[2];
                const float distance = (dx * dx + dy * dy) + dz * dz;
                if (distance > 90000.f)
                    runToLocation(target->getPosition());
                else if (distance > 22500.f)
                    walkToLocation(target->getPosition());
                else {
                    goToIdle();
                    turnToward(target->getPosition());
                }
            }
        }
    }
    // OG-721, a deliberate deviation (PLAYER.md "OG-721"): the original (0x2f4232..0x2f425e) ends the turn during a walk, too.
    if (movement.turning && turnToward(movement.turnDirection, movement.turnSpeed) && !turnWaitsForWalk()) {
        setAnimation(getSpecificAnimation(165), 1.f, false, false, false);
        movement.turning = false;
        movement.turnDirection = {0, 0, 0};
    }
    checkForWeaponReload();
    if (exitPending && !isCurrentAnimation(15) && !isCurrentAnimation(13) && !isCurrentAnimation(16) &&
        !isCurrentAnimation(14)) {
        movement.movementFlags &= ~std::uint32_t(0x400);
        resetCollisions();
        setVehicle(nullptr);
        exitPending = false;
    }
}

// ---------------------------------------------------------------- base bodies (OG-112)
void RetailCharacter::setDestination(const RetailActorHeadingPoint &point, std::int32_t limit) {
    movement.destinationCm = point;
    movement.destinationLimitSquared = limit * limit;
}

void RetailCharacter::characterWalkToLocation(const RetailActorHeadingPoint &point) {
    if (isDead()) // vt+0x54
        return;
    movement.movementFlags = (movement.movementFlags & 0xffffff00u) | 2; // asrs/lsls 8, orr 2
    turnToward(point);
    setAnimation(getSpecificAnimation(202), 1.f, true, true, false);
}

void RetailCharacter::characterRunToLocation(const RetailActorHeadingPoint &point) {
    if (isDead() || isDown()) // vt+0x54, then isDown through GOT+0x47c8
        return;
    movement.movementFlags = (movement.movementFlags & 0xffffff00u) | 4;
    turnToward(point);
    setAnimation(getSpecificAnimation(188), 1.f, true, true, false);
}

void RetailCharacter::characterStop() {
    // OG-643: Character::Stop 0x2f1d3d, the one body (retail_player.h).
    retailCharacterStop(
        movement.movementFlags, [this](std::int32_t request) { return getSpecificAnimation(request); },
        [this](std::int32_t id, float speed, bool loop, bool rootMotion, bool directional) {
            return setAnimation(id, speed, loop, rootMotion, directional);
        });
}

void RetailCharacter::startTurn(float speed) {
    const auto d = movement.turnDirection;
    if ((d[0] * d[0] + d[1] * d[1]) + d[2] * d[2] > 0.f) {
        movement.turnSpeed = speed;
        movement.turning = true;
        setAnimation(201, 1.f, true, false, false);
    }
}

void RetailCharacter::checkDestination() {
    // Character::CheckDestination 0x2f2135 is the one shared retailCheckDestination body (OG-612/OG-615).
    // LevelObject::canGoToPoint0x317fb5 reads the actor position through vt+0x30 (GetPosition) and the
    // PhysicAttributes index; the native steering actor takes that position, the body's owner identity and
    // the height pool index. GetPosition's Z is canGoToPoint's start height (0x3180c8..0x3180d0 direction,
    // 0x318406..0x31846e hit); the native query reads it from the owner's positionZCm, so it is stored there
    // first, as RetailVehicle's steering actor and CityCharacterBody do.
    auto &actor = requirePhysics().actor();
    const auto position = getPosition();
    actor.ownerState().positionZCm = position[2];
    const RetailSteeringActor steering{actor.ownerState(), b2Vec2(position[0], position[1]),
                                       actor.heightController().groupIndex() - 1};
    const auto d = movement.destinationCm;
    const auto result = retailCheckDestination(actor.physicsWorld(), steering, {d[0], d[1], d[2]});
    movement.destinationReachable = result.reachable;
    movement.adjustedDestinationCm = {result.adjustedCm.x, result.adjustedCm.y, result.adjustedCm.z};
}

std::shared_ptr<RetailCharacterVehicle> RetailCharacter::vehicleFieldValue() const {
    if (!vehicleKnown)
        return nullptr;
    auto live = vehicle.lock();
    if (!live)
        throw std::runtime_error("Character vehicle expired without its lifecycle clear.");
    return live;
}

void RetailCharacter::storeVehicleField(std::shared_ptr<RetailCharacterVehicle> value) {
    vehicle = value;
    vehicleKnown = bool(value);
}

// ---------------------------------------------------------------- Character::positionInVehicle 0x2f4a79 arithmetic
std::array<float, 4> retailCharacterSeatRotation(const std::array<float, 16> &vehicleAbsolute) {
    // GOT +0x33c8 quaternion::operator=(CMatrix4) of the copy, GOT +0x4130 quaternion::set(0, 0, 0x3fc90fdb),
    // GOT +0x4964 operator*(set, fromMatrix): Character::initInVehicle's seat rotation.
    return retailActorQuaternionMultiply(retailSceneYawQuaternion(1.57079637f),
                                         retailActorQuaternionFromMatrix(vehicleAbsolute));
}

std::array<float, 3> retailCharacterSeatPosition(bool left, bool lowVehicle, const std::array<float, 3> &door,
                                                 const std::array<float, 3> &right, const std::array<float, 3> &front) {
    const float side = lowVehicle ? 111.0f : 118.0f; // 0x42de0000 / 0x42ec0000 ([sp])
    const float ahead = lowVehicle ? 11.0f : 21.0f;  // 0x41300000 / 0x41a80000 ([sp + 4])
    // The right door: `adds rN, rN, #0x80000000` on each GetRight component (an exact sign flip).
    const std::array<float, 3> r = left ? right : std::array<float, 3>{-right[0], -right[1], -right[2]};
    std::array<float, 3> out{};
    for (std::size_t i = 0; i < 3; ++i) {
        const float sideTerm = side * r[i];       // __aeabi_fmul
        const float atDoor = sideTerm + door[i];  // __aeabi_fadd
        const float aheadTerm = ahead * front[i]; // __aeabi_fmul
        out[i] = atDoor + aheadTerm;              // __aeabi_fadd
    }
    return out;
}

// ---------------------------------------------------------------- vehicle 0x2f48b1
std::shared_ptr<RetailCharacterVehicle> RetailCharacter::vehicleField() {
    // Direct reads of Character+188; the original dereferences it unchecked.
    auto live = vehicleKnown ? vehicle.lock() : nullptr;
    if (!live)
        throw std::runtime_error(vehicleKnown ? "Character vehicle expired without its lifecycle clear."
                                              : "Character vehicle operation without a vehicle (original NULL deref).");
    return live;
}

void RetailCharacter::initInVehicle(std::shared_ptr<RetailCharacterVehicle> value) {
    hide();
    setVehicle(std::move(value)); // Virtual (Player overrides it).
    vehicleField()->setDriver(this);
    movement.movementFlags |= 0x400;
    removeCollisions();
    setPosition(vehicleField()->getPosition()); // Virtual SetPosition.
    const auto transform = vehicleField()->absoluteTransformation(); // CMatrix4 copy (EM4CONST_COPY).
    const auto seat = retailCharacterSeatRotation(transform); // GOT +0x33c8 / +0x4130 / +0x4964 (OG-326)
    if (!sceneNode())
        throw std::runtime_error("Character::initInVehicle requires its scene (original NULL deref).");
    sceneNode()->root().setRotation(seat); // sceneNode vt+0xac directly.
    const bool low = vehicleField()->isLowVehicle(); // 111 / 11 (low), 118 / 21
    const auto door = vehicleField()->leftDoorAbsolutePosition();
    const auto r = vehicleField()->getRight();
    const auto f = vehicleField()->getFront();
    // OG-326: Character::positionInVehicle's left-door seat (initInVehicle computes x and y only).
    const auto seatPosition = retailCharacterSeatPosition(true, low, door, r, f);
    const float x = seatPosition[0];
    const float y = seatPosition[1];
    auto *body = requirePhysics().actor().body();
    if (!body)
        throw std::runtime_error("Character::initInVehicle requires its collision body (original NULL deref).");
    body->SetXForm(b2Vec2(x / 100.f, y / 100.f), 0.f); // No refilter here.
    setAnimation(vehicleField()->seatedAnimation(), 1.f, false, false, false);
}

// ---------------------------------------------------------------- death / damage
void retailCharacterDie(RetailCharacterDieVictim &c, bool animate) {
    c.clearFollow();
    if (!c.isPlayer() && c.lockTargetsSelf())
        c.clearLockTarget();
    const auto current = c.currentAnimation();
    if (animate && current != 86 && current != 162 && current != 175 && current != 24 && current != 25 &&
        current != 17 && current != 18 && current != 19 && current != 20 && current != 21) {
        if (!(c.movementFlags() & 0x08000000))
            c.setAnimation(175);
        else
            c.setAnimation(86);
        c.movementFlags() |= 0x2000;
    } else {
        c.movementFlags() |= 0x4000;
    }
    c.showBloodPuddle(c.shadowAbsolutePosition());
    if (c.isPlayer())
        c.removeBloodPuddle();
    c.recordDeath();
}

void RetailCharacter::die(bool animate) {
    // OG-489: the body is retailCharacterDie over this Character.
    struct Victim final : RetailCharacterDieVictim {
        RetailCharacter &c;
        explicit Victim(RetailCharacter &character) : c(character) {}
        void clearFollow() override {
            c.follow.reset();
            c.followKnown = false;
        }
        bool isPlayer() override { return c.isPlayer(); }
        bool lockTargetsSelf() override { return c.lock().targets(c); }
        void clearLockTarget() override { c.lock().setTarget(nullptr); }
        std::int32_t currentAnimation() override { return c.movement.animation.animation; }
        std::uint32_t &movementFlags() override { return c.movement.movementFlags; }
        void setAnimation(std::int32_t id) override { c.setAnimation(id, 1.f, false, false, false); }
        RetailActorHeadingPoint shadowAbsolutePosition() override {
            // shadowNode->getAbsolutePosition() (vt+0xb8): the cached absolute translation.
            const auto &m = c.requireShadow().absolute();
            return {m[12], m[13], m[14]};
        }
        void showBloodPuddle(const RetailActorHeadingPoint &p) override { c.owners.host.showBloodPuddle(c, p); }
        void removeBloodPuddle() override { c.removeBloodPuddle(); }
        void recordDeath() override { c.owners.host.recordDeath(c); }
    } victim{*this};
    retailCharacterDie(victim, animate);
}

void retailCharacterShooted(RetailCharacterShootedVictim &v, std::int32_t amount, RetailLevelObject *source) {
    if (v.isDying() || v.currentAnimation() == 164 || v.isDead() || (v.movementFlags() & 0x10000))
        return;
    v.applyDamage(amount, source, false);
    if (!v.isPlayer()) {
        if (v.isDown())
            v.setAnimation(162);
        else if (!(v.lrand48() & 1))
            v.setAnimation(84);
        else
            v.setAnimation(85);
    }
    if (v.isPlayer())
        v.playSound(129);
    if (!v.lockTargetsSelf())
        return;
    v.activateLockBillboard();
}

void RetailCharacter::shooted(std::int32_t amount, RetailLevelObject *source) {
    // Character::shooted 0x2f6b31 over this Character (OG-422: the body is retailCharacterShooted).
    struct Victim final : RetailCharacterShootedVictim {
        RetailCharacter &c;
        explicit Victim(RetailCharacter &character) : c(character) {}
        bool isDying() override { return c.isDying(); }
        std::int32_t currentAnimation() override { return c.currentAnimationId(); }
        bool isDead() override { return c.isDead(); }
        std::uint32_t movementFlags() override { return c.movement.movementFlags; }
        void applyDamage(std::int32_t amount, RetailLevelObject *source, bool flag) override {
            c.applyDamage(amount, source, flag);
        }
        bool isPlayer() override { return c.isPlayer(); }
        bool isDown() override { return c.isDown(); }
        std::int32_t lrand48() override { return c.owners.random.lrand48(); }
        void setAnimation(std::int32_t id) override { c.setAnimation(id, 1.f, false, false, false); }
        void playSound(std::int32_t id) override { c.owners.host.playSound(id); }
        bool lockTargetsSelf() override { return c.lock().targets(c); }
        void activateLockBillboard() override {
            c.lock();
            c.owners.host.activateLockBillboard();
        }
    } victim{*this};
    retailCharacterShooted(victim, amount, source);
}

void retailCharacterPunched(RetailCharacterPunchedVictim &v, std::int32_t animation, std::int32_t damage,
                            RetailLevelObject *attacker) {
    if (v.movementFlags() & 0x10000)
        return;
    v.applyDamage(damage, attacker, true);
    std::int32_t voice = -1;
    if (!v.isPlayer() && v.lrand48() % 100 < 30) {
        switch (v.lrand48() % 3) {
        case 0: voice = v.driverBehavior() == 0 ? 245 : 242; break;
        case 1: voice = v.driverBehavior() == 0 ? 231 : 238; break;
        case 2: voice = v.driverBehavior() == 0 ? 240 : 237; break;
        }
    }
    auto play = [&](std::int32_t id) { v.playSound(id); };
    switch (animation) {
    case 90:
    case 91:
        v.setAnimation(162);
        if (v.isPlayer()) play(129);
        break;
    case 92:
        v.setAnimation(85);
        if (v.isPlayer()) play(129);
        if (voice != -1) play(voice);
        break;
    case 93:
    case 94:
        v.setAnimation(84);
        if (v.isPlayer()) play(151);
        if (voice != -1) play(voice);
        break;
    case 95:
        v.setAnimation(86);
        if (v.isPlayer()) play(129);
        if (voice != -1) play(voice);
        break;
    case 144:
        v.setAnimation(83);
        if (v.isPlayer()) play(151);
        if (voice != -1) play(voice);
        break;
    }
    switch (v.lrand48() % 3) {
    case 0: play(152); break;
    case 1: play(128); break;
    case 2: play(139); break;
    }
    if (v.tableCategory() == 5) {
        v.raiseNpcEvent8();
        const auto category = v.npcCategory428();
        if (category == 3)
            v.raisePlayerEvent(category);
    }
    if (v.lockTargetsSelf())
        v.activateLockBillboard();
}

void RetailCharacter::punched(std::int32_t animation, std::int32_t damage, RetailLevelObject *attacker) {
    // Character::punched 0x2f6c45 over this Character (OG-415: the body is retailCharacterPunched).
    struct Victim final : RetailCharacterPunchedVictim {
        RetailCharacter &c;
        explicit Victim(RetailCharacter &character) : c(character) {}
        std::uint32_t movementFlags() override { return c.movement.movementFlags; }
        void applyDamage(std::int32_t amount, RetailLevelObject *source, bool flag) override {
            c.applyDamage(amount, source, flag);
        }
        bool isPlayer() override { return c.isPlayer(); }
        std::int32_t lrand48() override { return c.owners.random.lrand48(); }
        std::int32_t driverBehavior() override {
            if (!c.driverBehavior)
                throw std::logic_error("Character driverBehavior (+240) read before any write.");
            return *c.driverBehavior;
        }
        void setAnimation(std::int32_t id) override { c.setAnimation(id, 1.f, false, false, false); }
        void playSound(std::int32_t id) override { c.owners.host.playSound(id); }
        std::int32_t tableCategory() override { return c.tableCategory(); }
        void raiseNpcEvent8() override { c.owners.host.raiseNpcEvent(8, c); }
        std::int32_t npcCategory428() override { return c.npcCategory428(); }
        void raisePlayerEvent(std::int32_t category) override { c.owners.host.raisePlayerEvent(category); }
        bool lockTargetsSelf() override { return c.lock().targets(c); }
        void activateLockBillboard() override {
            c.lock();
            c.owners.host.activateLockBillboard();
        }
    } victim{*this};
    retailCharacterPunched(victim, animation, damage, attacker);
}

void retailCharacterHitByCar(RetailHitByCarVictim &c, std::int32_t direction, float speed) {
    if (c.movementFlags() & 0x10000)
        return;
    std::int32_t damage = 0;
    if (speed < 50.f) {
        if (c.isPlayer())
            damage = static_cast<std::int32_t>(static_cast<float>(c.maxHealth()) / 3.f * 0.29999998f);
        else
            damage = static_cast<std::int32_t>(static_cast<float>(c.maxHealth()) * 0.29999998f);
        speed = 1.f;
    } else if (speed >= 50.f) {
        if (c.isPlayer())
            damage = static_cast<std::int32_t>(static_cast<float>(c.maxHealth()) / 3.f);
        else
            damage = static_cast<std::int32_t>(static_cast<float>(c.maxHealth()));
        speed = 2.f;
    }
    c.applyDamage(damage, true);
    switch (direction) {
    case 0: case 1: c.setAnimation(19, speed); break;
    case 2: c.setAnimation(18, speed); break;
    case 3: c.setAnimation(17, speed); break;
    case 6: case 7: c.setAnimation(20, speed); break;
    case 4: case 5: c.setAnimation(21, speed); break;
    default: break;
    }
    if (c.isPlayer()) {
        c.setPlayerHitByCar();
        c.playSound(c.lrand48() % 100 < 50 ? 151 : 129);
    } else {
        if (c.health() <= 0)
            c.die();
        c.setNpcHitByCar();
    }
}

void RetailCharacter::hitByCar(std::int32_t direction, float speed, RetailLevelObject *source) {
    struct Victim final : RetailHitByCarVictim {
        RetailCharacter &c;
        RetailLevelObject *source;
        Victim(RetailCharacter &character, RetailLevelObject *s) : c(character), source(s) {}
        std::uint32_t movementFlags() override { return c.movement.movementFlags; }
        bool isPlayer() override { return c.isPlayer(); }
        std::int32_t maxHealth() override { return c.getMaxHealth(); }
        void applyDamage(std::int32_t amount, bool bypass) override { c.applyDamage(amount, source, bypass); }
        std::int32_t health() override { return c.currentHealth; }
        void setAnimation(std::int32_t id, float speed) override { c.setAnimation(id, speed, false, true, false); }
        void die() override { c.die(false); }
        void setNpcHitByCar() override { c.setNpcHitByCar(true); }
        void setPlayerHitByCar() override {
            auto *player = c.owners.host.player();
            if (!player)
                throw std::runtime_error("Player disappeared between GetPlayer calls.");
            player->setPlayerHitByCar();
        }
        void playSound(std::int32_t id) override { c.owners.host.playSound(id); }
        std::int32_t lrand48() override { return static_cast<std::int32_t>(c.owners.random.lrand48()); }
    } victim{*this, source};
    retailCharacterHitByCar(victim, direction, speed);
}

// ===========================================================================
// Character combat (OG-143). Original float operation order is kept: vector
// sums are per component, dot products are (x*x' + y*y') + z*z', normalize is
// the original vector normalize (retailSceneNormalizeVector).
// ===========================================================================
namespace {
using CPoint = RetailCombatPoint;
using CCtx = RetailCharacterCombatContext;

CPoint sub(const CPoint &a, const CPoint &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
CPoint add(const CPoint &a, const CPoint &b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
CPoint mul(const CPoint &a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot3(const CPoint &a, const CPoint &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float length3(const CPoint &a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }

std::int32_t fist(CCtx c, std::int32_t index) {
    // s_fistsCombatSequence[index]: the original reads out of bounds for any
    // other index; the native port rejects it.
    if (index < 0 || index >= 7)
        throw RetailCombatError("s_fistsCombatSequence index out of range (original out-of-bounds read).");
    return c.globals.fistsCombatSequence[static_cast<std::size_t>(index)];
}

RetailCombatObject requireTarget(CCtx c) {
    RetailCombatObject t = c.self.combatTarget();
    if (!t)
        throw RetailCombatError("Character combat target is NULL (original NULL dereference).");
    return t;
}

bool objectIsDown(CCtx c, RetailCombatObject o) { // Character::isDown0x2f1581 on another Character
    const std::int32_t a = c.host.objectAnimation(o);
    return a == -1 || a == 162;
}
bool objectIsDying(CCtx c, RetailCombatObject o) { // Character::isDying0x2f15a1
    const std::int32_t a = c.host.objectAnimation(o);
    return a == 86 || a == 175;
}
bool isCurrent(CCtx c, std::int32_t id) { return c.self.combatAnimation() == id; } // 0x2f156d

// The shared victim test of kick0x2f6fb9 / punch0x2f710d.
bool victimHittable(CCtx c, RetailCombatObject victim) {
    return !objectIsDying(c, victim) && c.host.objectAnimation(victim) != 164 && !c.host.objectIsDead(victim) &&
           (!objectIsDown(c, victim) || static_cast<std::uint32_t>(c.self.combatAnimation() - 90) <= 1u);
}

void nextPunch(CCtx c) { // 0x2f1635
    if (++c.self.combatPunchIndex() > 4)
        c.self.combatPunchIndex() = 1;
}
void nextKick(CCtx c) { // 0x2f1649
    if (++c.self.combatKickIndex() > 6)
        c.self.combatKickIndex() = 5;
}
} // namespace

RetailCombatWeapon &RetailCharacterCombat::combatWeapon() {
    RetailCombatWeapon *w = combatWeaponOrNull();
    if (!w)
        throw RetailCombatError("Character getWeapon() is NULL (original NULL dereference).");
    return *w;
}

bool RetailCombatWeapon::isGun() {
    const std::int32_t t = weaponType();
    return (t >= 1 && t <= 6) || t == 8;
}

bool retailCharacterIsFacingTarget(CCtx c, RetailCombatObject object) {
    const float threshold = c.host.objectCategory(object) == 3 ? 0.95f : 0.99f;
    CPoint direction = sub(c.host.objectPosition(object), c.self.combatPosition());
    direction[2] = 0.f;
    direction = retailSceneNormalizeVector(direction);
    CPoint front = c.self.combatFront();
    front[2] = 0.f;
    front = retailSceneNormalizeVector(front);
    return dot3(front, direction) > threshold;
}

bool retailCharacterTurnTowardTarget(CCtx c, RetailCombatObject object, float step) {
    const CPoint direction = retailSceneNormalizeVector(sub(c.self.combatPosition(), c.host.objectPosition(object)));
    const CPoint right = c.self.combatRight();
    const float d = dot3(right, direction);
    const float sign = d > 0.f ? 1.f : -1.f;
    // turnSceneNode: rotation * quaternion(0, 0, sign * step * -radiansPerDegree).
    const auto rotation = c.self.combatRotation();
    c.self.combatSetRotation(
        retailActorQuaternionMultiply(rotation, retailSceneYawQuaternion((sign * step) * -0.017453292519943295f)));
    return d < 0.01f && d > -0.01f;
}

void retailCharacterTurnTowardTarget(CCtx c, float step) {
    RetailCombatObject t = c.self.combatTarget();
    if (t && !retailCharacterIsFacingTarget(c, t))
        retailCharacterTurnTowardTarget(c, t, step);
}

bool retailCharacterIsTargetInRange(CCtx c, float range, float degrees) {
    RetailCombatObject t = c.self.combatTarget();
    if (!t)
        return false;
    CPoint direction = sub(c.host.objectPosition(t), c.self.combatPosition());
    if (length3(direction) <= range) {
        direction = retailSceneNormalizeVector(direction);
        const CPoint front = c.self.combatFront();
        // The retail check squares the vertical component of the direction.
        const float d = direction[0] * front[0] + direction[1] * front[1] + direction[2] * direction[2];
        float bounded = d < -1.f ? -1.f : d;
        bounded = bounded < 1.f ? bounded : 1.f;
        const float angle = std::acos(bounded) * (180.0f / 3.14159265358979323846f);
        if (angle < degrees)
            return angle > -degrees;
    }
    return false;
}

void retailCharacterRunToTarget(CCtx c, std::int32_t distance) {
    RetailCombatObject t = c.self.combatTarget();
    if (!t || isCurrent(c, 83) || isCurrent(c, 84) || isCurrent(c, 85) || (c.self.combatFlags240() & 0x10000000u))
        return;
    if (distance > 0) {
        const CPoint targetPosition = c.host.objectPosition(t);
        const CPoint direction = retailSceneNormalizeVector(sub(c.self.combatPosition(), targetPosition));
        c.self.combatRunToLocation(add(mul(direction, static_cast<float>(distance)), targetPosition));
    } else {
        c.self.combatRunToLocation(c.host.objectPosition(t));
    }
}

void retailCharacterGoToCombatIdle(CCtx c) {
    std::uint32_t &flags = c.self.combatFlags240();
    std::int32_t id;
    switch (c.self.combatWeapon().weaponType()) {
    case 0: id = 89; break;
    case 1: id = c.self.combatCategory() == 5 && c.self.combatCategory428() == 3 ? 55 : 50; break;
    case 2: case 6: id = 59; break;
    case 3: case 4: id = 73; break;
    case 5: id = 50; break;
    case 7: case 8: id = 64; break;
    default: return;
    }
    flags |= 0x04000000u;
    c.self.combatSetAnimation(id, 1.f, true, false, false);
}

void retailCharacterReady(CCtx c, float speed) {
    if (!isCurrent(c, c.self.combatSpecificAnimation(165)))
        return;
    std::int32_t id;
    switch (c.self.combatWeapon().weaponType()) {
    case 0:
        c.self.combatSetAnimation(143, speed, false, false, false);
        c.self.combatPunchIndex() = 0;
        c.self.combatPunchLast() = 0;
        c.self.combatKickIndex() = 5;
        return;
    case 1: id = c.self.combatCategory() == 5 && c.self.combatCategory428() == 3 ? 141 : 140; break;
    case 2: case 6: id = 142; break;
    case 3: case 4: id = 146; break;
    case 5: id = 140; break;
    case 7: id = 138; break;
    case 8: id = 145; break;
    default: return;
    }
    c.self.combatSetAnimation(id, speed, false, false, false);
}

bool retailCharacterShoot(CCtx c, float speed, bool pressed) {
    std::uint32_t &flags = c.self.combatFlags240();
    // ShootingGuard: every return clears 0x20000000 last.
    struct Guard {
        std::uint32_t &f;
        ~Guard() { f &= ~0x20000000u; }
    } guard{flags};
    c.host.combatRealTime(); // the value is unused
    RetailCombatWeapon &weapon = c.self.combatWeapon();
    const std::int32_t type = weapon.weaponType();
    if (!weapon.isReady(c.self.combatCategory() == 5))
        return false;
    flags &= ~0x10000000u;
    if (pressed) {
        flags &= ~0x200000u;
        c.self.combatGoToIdle();
        retailCharacterReady(c, 1.f);
        flags |= 0x4000000u;
        retailCharacterSwitchCombatAnimation(c);
    }
    auto pick = [&](std::int32_t a, std::int32_t ida, std::int32_t b, std::int32_t idb) {
        if (type == a)
            c.self.combatSetAnimation(ida, speed, false, false, false);
        else if (type == b)
            c.self.combatSetAnimation(idb, speed, false, false, false);
    };
    if (flags & 0x200000u) {
        switch (c.self.combatAnimation()) {
        case 138: flags |= 0x10000000u; c.self.combatSetAnimation(69, speed, false, false, false); break;
        case 140: flags |= 0x10000000u; pick(1, 53, 5, 52); break;
        case 141: flags |= 0x10000000u; c.self.combatSetAnimation(57, speed, false, false, false); break;
        case 142: flags |= 0x10000000u; pick(2, 62, 6, 61); break;
        case 145: flags |= 0x10000000u; pick(7, 69, 8, 70); break;
        case 146: flags |= 0x10000000u; pick(3, 78, 4, 77); break;
        default: break;
        }
        flags &= ~0x200000u;
        return false;
    }
    switch (c.self.combatAnimation()) {
    case 36: case 42: case 165: case 166: case 169:
        flags |= 0x200000u;
        retailCharacterReady(c, 1.f);
        return false;
    case 50: flags |= 0x10000000u; pick(1, 53, 5, 52); return false;
    case 55: flags |= 0x10000000u; c.self.combatSetAnimation(57, speed, false, false, false); return false;
    case 59: flags |= 0x10000000u; pick(2, 62, 6, 61); return false;
    case 64: flags |= 0x10000000u; pick(7, 69, 8, 70); return false;
    case 73: flags |= 0x10000000u; pick(3, 78, 4, 77); return false;
    case 52: case 53: case 57: case 61: case 62: case 69: case 70: case 77: case 78:
        break;
    default:
        return false;
    }
    RetailCombatObject target = c.self.combatTarget();
    if (weapon.isGun()) {
        RetailCombatObject hit = nullptr;
        CPoint point{}, direction{}, rayDirection{}, normal{};
        CPoint source = c.self.combatPosition();
        source[2] = weapon.position()[2];
        if (target) {
            float noise[3];
            for (float &n : noise)
                n = (static_cast<float>(c.host.combatRand48() % 100) - 50.0f) / 50.0f;
            const CPoint scaled = mul({noise[0], noise[1], noise[2]},
                                      200.0f - static_cast<float>(c.self.combatAccuracy() * 2));
            direction = sub(add(c.host.objectPosition(target), scaled), weapon.position());
            rayDirection = sub(add(c.host.objectPosition(target), scaled), source);
            if (c.host.objectCategory(target) == 3) {
                direction[2] += 100.0f;
                rayDirection[2] += 100.0f;
            }
            direction = retailSceneNormalizeVector(direction);
            rayDirection = retailSceneNormalizeVector(rayDirection);
        } else {
            direction = c.self.combatFront();
            rayDirection = c.self.combatFront();
        }
        bool blocked = c.host.castRay(c.self.combatSelf(), source,
                                      mul(rayDirection, static_cast<float>(weapon.range())), point, normal, hit);
        if (hit) {
            if (c.host.objectCategory(hit) != 8 && hit != c.host.playerVehicle() && !(c.host.objectFlags4(hit) & 4u)) {
                blocked = true;
            } else if (c.host.objectCategory(hit) == 5) {
                if (c.self.combatCategory() == 5) {
                    const std::int32_t hitFaction = c.host.objectFaction(hit);
                    if (c.self.combatFaction() != 0 && hitFaction == c.self.combatFaction())
                        blocked = true;
                } else if (c.self.combatCategory() == 8 && c.host.factions().isFactionFriendly(c.host.objectFaction(hit))) {
                    blocked = true;
                }
            }
        }
        if (hit && (c.host.objectCategory(hit) == 8 || c.host.objectCategory(hit) == 5)) {
            retailCharacterShowBloodSplash(c, point);
            weapon.shoot(true, add(weapon.position(), mul(direction, 7500.0f)), normal);
        } else {
            weapon.shoot(blocked, blocked ? add(weapon.position(), mul(direction, 7500.0f)) : point, normal);
        }
        if (!blocked && hit) {
            const std::int32_t category = c.host.objectCategory(hit);
            if ((category == 8 && c.host.playerUnknown372() == 0) || c.host.objectCategory(hit) == 5 ||
                c.host.objectCategory(hit) == 3)
                c.host.objectShooted(hit, weapon.damage(), c.self.combatSelf());
            if (c.host.objectCategory(hit) == 8) {
                const CPoint incoming = retailSceneNormalizeVector(sub(weapon.position(), point));
                const CPoint camera = retailSceneNormalizeVector(sub(c.host.cameraPosition(), c.host.cameraLookAt()));
                const float d = dot3(incoming, camera);
                if (d > 0.5f)
                    c.host.hitWarning(1);
                else if (d < -0.5f)
                    c.host.hitWarning(0);
                else if (incoming[2] * camera[2] + (incoming[0] * -camera[1] + camera[0] * incoming[1]) < 0.0f)
                    c.host.hitWarning(2);
                else
                    c.host.hitWarning(3);
            }
        }
    } else if (weapon.isProjectile()) {
        CPoint direction;
        if (target) {
            const CPoint targetPosition = c.host.objectPosition(target);
            const CPoint ownPosition = c.self.combatPosition();
            direction = {targetPosition[0] - ownPosition[0], targetPosition[1] - ownPosition[1],
                         targetPosition[2] - ownPosition[2] - 25.0f};
        } else {
            direction = c.self.combatFront();
        }
        weapon.shootProjectile(retailSceneNormalizeVector(direction));
    }
    return true;
}

bool retailCharacterAttack(CCtx c) {
    switch (c.self.combatWeapon().weaponType()) {
    case 0: {
        RetailCombatObject t = c.self.combatTarget();
        if (t && (c.host.objectCategory(t) == 5 || c.host.objectCategory(t) == 8) && objectIsDown(c, t) &&
            retailCharacterIsTargetInRange(c, static_cast<float>(c.self.combatWeapon().range() * 2),
                                           static_cast<float>(c.self.combatWeapon().cone())))
            return retailCharacterKick(c);
        return retailCharacterPunch(c);
    }
    case 1: case 2: case 3: case 4: case 5: case 6: case 7: case 8:
        return c.self.combatShoot(1.f, false);
    default:
        return false;
    }
}

bool retailCharacterKick(CCtx c) {
    std::uint32_t &flags = c.self.combatFlags240();
    bool kicked = isCurrent(c, 89);
    if (kicked) {
        flags |= 0x10000000u;
        c.self.combatSetAnimation(fist(c, c.self.combatKickIndex()), 1.f, false, false, false);
    } else if (isCurrent(c, c.self.combatSpecificAnimation(165))) {
        flags |= 0x1c000000u;
        c.self.combatSetAnimation(fist(c, 5), 1.f, false, false, false);
        c.self.combatKickIndex() = 5;
    } else {
        flags &= ~0x20000000u;
        return false;
    }
    RetailCombatObject victim = requireTarget(c);
    if (victimHittable(c, victim)) {
        const float x = c.host.objectPosition(victim)[0];
        const float y = c.host.objectPosition(victim)[1];
        const float z = c.host.objectPosition(victim)[2];
        retailCharacterShowBloodSplash(c, {x, y, z});
        c.host.objectPunched(victim, c.self.combatAnimation(), c.self.combatWeapon().damage(), c.self.combatSelf());
        nextKick(c);
    }
    kicked = true;
    flags &= ~0x20000000u;
    return kicked;
}

// Character::punch 0x2f710d's target filter (OG-447: shared with the CityPlayback player's punch). The host reads
// keep the earlier inline order: s_type, then PlayerTest +372 (the Player) or LevelObject +4 (0x2f71cc), then
// s_type again for the 5 (0x2f71d2) and 3 (0x2f71d8) tests.
RetailPunchTarget retailCharacterPunchTarget(RetailCharacterCombatHost &host, RetailCombatObject t) {
    if (!t) // 0x2f71b4
        return RetailPunchTarget::none;
    if (host.objectCategory(t) == 8) { // 0x2f71c6
        if (!host.playerUnknown372()) // 0x2f73d0
            return RetailPunchTarget::character;
    } else if (!(host.objectFlags4(t) & 4u)) { // 0x2f71cc lsls #0x1d / bpl
        return RetailPunchTarget::none;
    }
    if (host.objectCategory(t) == 5) // 0x2f71d2
        return RetailPunchTarget::character;
    if (host.objectCategory(t) == 3) // 0x2f71d8
        return RetailPunchTarget::vehicle;
    return RetailPunchTarget::none;
}

bool retailCharacterPunch(CCtx c) {
    std::uint32_t &flags = c.self.combatFlags240();
    if (isCurrent(c, 89)) {
        if (c.self.combatPunchIndex() == c.self.combatPunchLast())
            c.self.combatPunchIndex() = 1;
        flags |= 0x10000000u;
        c.self.combatSetAnimation(fist(c, c.self.combatPunchIndex()), 1.f, false, true, false);
        c.self.combatPunchLast() = c.self.combatPunchIndex();
    } else if (isCurrent(c, c.self.combatSpecificAnimation(165))) {
        flags |= 0x1c000000u;
        c.self.combatSetAnimation(fist(c, 0), 1.f, false, true, false);
        c.self.combatPunchIndex() = 1;
        c.self.combatPunchLast() = 1;
    } else {
        flags &= ~0x20000000u;
        return false;
    }
    switch (c.host.combatRand48() % 3) {
    case 0: c.host.combatPlaySound(145); break;
    case 1: c.host.combatPlaySound(146); break;
    case 2: c.host.combatPlaySound(154); break;
    default: break;
    }
    RetailCombatObject t = c.self.combatTarget();
    if (t) {
        const RetailPunchTarget path = retailCharacterPunchTarget(c.host, t);
        if (path == RetailPunchTarget::character) {
            if (retailCharacterIsTargetInRange(c, static_cast<float>(c.self.combatWeapon().range()),
                                               static_cast<float>(c.self.combatWeapon().cone()))) {
                RetailCombatObject victim = c.self.combatTarget();
                if (victimHittable(c, victim)) {
                    const float height = c.self.combatHeight156() * 0.5f;
                    c.host.objectPosition(victim); // victim->position(): the value is unused
                    const float x = c.host.objectPosition(c.self.combatTarget())[0];
                    const float y = c.host.objectPosition(c.self.combatTarget())[1];
                    const float z = c.host.objectPosition(c.self.combatTarget())[2] + height;
                    retailCharacterShowBloodSplash(c, {x, y, z});
                    c.host.objectPunched(victim, c.self.combatAnimation(), c.self.combatWeapon().damage(),
                                         c.self.combatSelf());
                    nextPunch(c);
                }
            }
        } else if (path == RetailPunchTarget::vehicle) {
            c.host.objectApplyDamage(t, 5, c.self.combatSelf(), true);
            nextPunch(c);
        }
    }
    flags &= ~0x20000000u;
    return true;
}

void retailCharacterSwitchAnimation(CCtx c) {
    std::int32_t &next = c.self.combatNextAnimation();
    if (next != -1) {
        c.self.combatSetAnimation(next, 1.f, true, true, false);
        c.self.combatNextAnimation() = -1;
    } else if (!retailCharacterSwitchMoveAnimation(c)) {
        retailCharacterSwitchCombatAnimation(c);
    }
}

bool retailCharacterSwitchMoveAnimation(CCtx c) {
    std::uint32_t &flags = c.self.combatFlags240();
    auto set = [&](std::int32_t id, bool loop, bool root) { c.self.combatSetAnimation(id, 1.f, loop, root, false); };
    auto rocket = [&](std::int32_t withRocket, std::int32_t other) {
        // getWeapon() is NULL-checked here (0x2f6a.. tests r0 before getWeaponType).
        if (c.self.combatWeaponOrNull() && c.self.combatWeaponOrNull()->weaponType() == 7)
            set(withRocket, true, true);
        else
            set(other, true, true);
    };
    switch (c.self.combatAnimation()) {
    case 7: case 8: case 30: case 31: case 32: case 33:
        c.self.combatHijacked();
        return true;
    case 2: case 4:
        c.self.combatPositionInVehicle(false);
        [[fallthrough]];
    case 1: case 3: {
        flags &= ~0x10000u;
        flags |= 0x400u;
        RetailCombatSeatVehicle &vehicle = c.self.combatVehicle();
        set(vehicle.seatedAnimation(), true, false);
        c.self.combatHide();
        if (vehicle.immobilized()) {
            vehicle.mobilize();
            // getDriver()->isPlayer(): Character::isPlayer0x2f1999 compares this with
            // GetPlayer()+4 and does not dereference a NULL driver.
            RetailCombatObject driver = vehicle.driver();
            if (driver && driver == c.host.playerObject())
                c.host.controlUnlock();
        }
        if (!vehicle.named())
            vehicle.setFlags4Bit80();
        if (vehicle.driver() != c.self.combatSelf())
            return true;
        if (c.self.combatCategory() == 5 && (c.self.combatFlags356() & 0x40u)) {
            c.host.addVehicleAi(vehicle.object(), 8);
            if ((c.host.playerFlags240() & 0x400u) && c.host.playerVehicle())
                vehicle.setAiTarget(c.host.playerVehicle());
            else
                vehicle.setAiTarget(c.host.playerObject());
            const std::uint32_t f = vehicle.flags344() | 0x400800u;
            vehicle.flags344() = f;
            std::uint32_t randomFlag = 0x100000u;
            if (!(c.host.combatRand48() & 1))
                randomFlag = 0x200000u;
            vehicle.flags344() = f | randomFlag;
            if (vehicle.aiTarget()) {
                vehicle.copy188To776();
                vehicle.flags344() |= 0x1000u;
            }
        } else {
            c.host.addVehicleAi(vehicle.object(), 0);
        }
        c.host.raiseNpcDespawn(c.self.combatSelf());
        return true;
    }
    case 17: case 18: case 19: case 20: case 21:
        if (!c.self.combatIsDead())
            c.self.combatRemoveCollisions();
        set(-1, false, false);
        return true;
    case 14: case 16: c.self.combatExitVehicle(false); return true;
    case 13: case 15: c.self.combatExitVehicle(true); return true;
    case 10: case 12:
        c.self.combatShadowSetVisible(false);
        if (flags & 0x40000u) { c.self.combatCloseVehicleDoorFromInside(false); flags &= ~0x40000u; }
        if (flags & 0x80000u) { c.self.combatThrowOutDriver(false); flags &= ~0x80000u; }
        return true;
    case 9: case 11:
        c.self.combatShadowSetVisible(false);
        if (flags & 0x40000u) { c.self.combatCloseVehicleDoorFromInside(true); flags &= ~0x40000u; }
        return true;
    case 174: case 150: rocket(155, 154); return true;
    case 156: rocket(149, 148); return true;
    case 26: case 28: case 27: case 29: {
        const bool left = c.self.combatAnimation() == 26 || c.self.combatAnimation() == 28;
        if (flags & 0x20000u) { c.self.combatGetInVehicle(left); flags &= ~0x20000u; }
        else { set(89, true, false); flags &= ~0x10000000u; }
        return true;
    }
    case 22: case 23: {
        const bool left = c.self.combatAnimation() == 22;
        if (flags & 0x20000u) { flags &= ~0x20000u; c.self.combatGetInVehicle(left); }
        else if (flags & 0x100000u) { c.self.combatThrowOutDriver(left); flags &= ~0x100000u; }
        return true;
    }
    case 37: set(34, true, true); return true;
    case 38: case 43: case 168: case 171: case 180: case 191: case 194: case 200:
        set(c.self.combatSpecificAnimation(202), true, true);
        return true;
    case 0: case 173: case 205:
        set(c.self.combatSpecificAnimation(188), true, true);
        return true;
    case 151: case 157: set(c.self.combatSpecificAnimation(165), true, false); return true;
    case 41: set(36, true, true); return true;
    case 49: set(42, true, true); return true;
    case 35: set(c.self.combatSpecificAnimation(165), true, true); return true;
    default: return false;
    }
}

bool retailCharacterSwitchCombatAnimation(CCtx c) {
    std::uint32_t &flags = c.self.combatFlags240();
    auto set = [&](std::int32_t id, bool loop) { c.self.combatSetAnimation(id, 1.f, loop, false, false); };
    auto shootThen = [&](std::int32_t id) {
        c.self.combatShoot(1.f, false);
        flags &= ~0x10000000u;
        flags |= 0x20000000u;
        set(id, true);
    };
    auto readyThen = [&](std::int32_t id) {
        const std::uint32_t f = flags | 0x4000000u;
        flags = f;
        if (f & 0x200000u)
            c.self.combatShoot(1.f, false);
        else
            set(id, true);
    };
    switch (c.self.combatAnimation()) {
    case 86: case 175:
        if (flags & 0x2000u) {
            flags &= ~0x2000u;
            flags |= 0x4000u;
        }
        [[fallthrough]];
    case 87: case 88: case 162:
        set(-1, false);
        return true;
    case 83: case 84: case 85:
        if (c.self.combatIsPlayer())
            retailCharacterGoToCombatIdle(c);
        return true;
    case 67:
        if (c.self.combatWeapon().weaponType() == 7)
            c.self.combatWeapon().reloadRocket();
        [[fallthrough]];
    case 51: case 56: case 60: case 68: case 75: case 76:
        retailCharacterGoToCombatIdle(c);
        return true;
    case 164:
        set(c.self.combatSpecificAnimation(165), true);
        flags &= ~0x80000000u;
        if (!c.self.combatIsPlayer()) {
            c.self.combatResetCollisions();
            c.self.combatSetNpcHitByCar(false);
            if (flags & 0x40000000u) {
                c.host.addNpcAi(c.self.combatSelf(), 9);
                c.host.raiseNpcEvent(22, c.self.combatSelf());
                flags &= ~0x40000000u;
            }
            return true;
        }
        c.host.playerClearHitByCar();
        c.host.controlUnlock();
        return true;
    case 81: case 82: set(89, true); return true;
    case 78: case 77: shootThen(73); return true;
    case 70: shootThen(64); return true;
    case 69:
        c.self.combatShoot(1.f, false);
        if (c.self.combatWeapon().clip() <= 0)
            set(138, false);
        return true;
    case 146: readyThen(73); return true;
    case 145: readyThen(64); return true;
    case 138: set(64, true); return true;
    case 143: flags |= 0x4000000u; set(89, true); return true;
    case 142: readyThen(59); return true;
    case 141: readyThen(55); return true;
    case 140: readyThen(50); return true;
    case 66:
        set(169, true);
        if (flags & 0x400000u) {
            retailCharacterReady(c, 1.f);
            flags &= ~0x400000u;
        }
        return true;
    case 64:
        if (c.self.combatWeapon().weaponType() == 7) {
            const std::uint32_t f = flags | 0x4000000u;
            flags = f;
            if (f & 0x200000u)
                c.self.combatShoot(1.f, false);
        }
        return true;
    case 54: case 58: case 63: case 71: case 80: case 96:
        set(c.self.combatSpecificAnimation(165), true);
        if (flags & 0x400000u) {
            retailCharacterReady(c, 1.f);
            flags &= ~0x400000u;
        }
        return true;
    case 90: case 91: case 92: case 93: case 94: case 95: case 144:
        flags &= ~0x10000000u;
        flags |= 0x20000000u;
        set(89, true);
        return true;
    case 61: case 62: shootThen(59); return true;
    case 57: shootThen(55); return true;
    case 52: case 53: shootThen(50); return true;
    default:
        flags &= ~0x10000000u;
        return false;
    }
}

void retailCharacterShowBloodSplash(CCtx c, const CPoint &position) {
    if (!c.character.bloodOn)
        return;
    if (!c.globals.bloodSplash) {
        void *node = c.host.grabBloodSplash(c.globals.bloodSplashPool);
        c.globals.bloodSplash = node;
        if (!node)
            throw RetailCombatError("SceneNodeManager::grab returned NULL for s_bloodsplash (original NULL dereference).");
        c.host.setMaterialFlag(node, 2, false);
        c.host.setMaterialFlag(node, 16, true);
        c.host.setMaterialFlag(node, 128, false);
        c.host.addToRoot(node);
    }
    void *node = c.globals.bloodSplash;
    c.host.setNodeVisible(node, true);
    c.host.setNodePosition(node, position);
    c.host.updateNodeAbsolutePosition(node, true);
    c.host.restartBloodSplashTimeline(node);
}

// ---- OG-614: Character::updateAnimation 0x2f3489 (the one body; retail_character.h)
bool retailCharacterUpdateAnimation(RetailCharacterAnimationHost &host, float elapsed) {
    // 0x2f349a: AnimationInfo +168 (the animated root) NULL -> return true (0x2f3748), nothing read.
    if (!host.animationRootBound())
        return true;
    auto &clock = host.animationClock();
    // 0x2f34a6: an animation of -1 returns true (0x2f3748) with no evaluation.
    if (clock.animation == -1)
        return true;
    // The scene node (+16) is read only on the velocity path (0x2f35de vt+0x38 getAbsoluteTransformation):
    // elapsed * rate > 0 (0x2f357a), root motion +149 (0x2f3584), not directional +150 (0x2f359a) and the body +180
    // (0x2f35b4).
    const bool body = host.animationBodyPresent();
    const bool rootMotionPath = elapsed * clock.rate > 0 && clock.rootMotion;
    const bool velocityPath = rootMotionPath && !clock.directionalMotion && body;
    // OG-618: 0x2f359a +150 set goes to 0x2f374c, which reads the stored direction Character +0x38 / +0x3c
    // (0x2f3784 / 0x2f378c) before it tests +180 (0x2f37a6); the scene node is not read there.
    const bool directionalPath = rootMotionPath && clock.directionalMotion;
    std::array<float, 16> absolute{};
    if (velocityPath)
        absolute = host.animationAbsoluteTransformation();
    std::optional<std::array<float, 2>> direction;
    if (directionalPath)
        direction = host.animationStoredDirection();
    // 0x2f34b4..0x2f3572 / 0x2f369c..0x2f3746 (the clock, the animator's samples, the scaled displacement) and
    // 0x2f35a0..0x2f3652 (the velocity arithmetic) are advanceRetailAnimation (ROOT_MOTION.md, ARM-oracle checked).
    // OG-618: so is the +150 branch's: 0x2f374c..0x2f3782 length = (float)sqrt((double)((dX * dX + dY * dY) +
    // dZ * dZ)); 0x2f3788 length * +0x38; 0x2f3792..0x2f3796 inverse = 1.0f / (elapsed * 0.0001f); 0x2f37a0
    // vx = (length * +0x38) * inverse; 0x2f37a6..0x2f37ae +180 NULL -> 0x2f365a (no velocity: `body` false);
    // 0x2f37b0..0x2f37ba vy = (length * +0x3c) * inverse; 0x2f37c4 / 0x2f37e8 wake = vx != 0 || vy != 0.
    const auto &channel = host.animationRootChannel(clock.animation);
    auto *pose = host.animationPose(); // the animator +164 holds (0x2f34e2)
    const auto step = advanceRetailAnimation(clock, elapsed, &channel, absolute, body, direction,
                                             RetailAnimationInterpolation::linear, pose);
    if (step.bodyVelocity && !velocityPath && !(directionalPath && body))
        throw std::logic_error("Character::updateAnimation: a body velocity outside the 0x2f35de / 0x2f37b0 paths.");
    if (!step.evaluated)
        throw std::logic_error("Character::updateAnimation 0x2f3489: a bound root and an animation, but no evaluation.");
    if (step.bodyVelocity) {
        // 0x2f35b6..0x2f35dc: WakeUp (flags &= ~8, sleepTime = 0) when dX or dY over the frame is not zero, then
        // 0x2f3656 / 0x2f3658: linearVelocity (+0x40 / +0x44).
        // OG-618, +150: 0x2f37cc..0x2f37d6 the same inline WakeUp when vx or vy is not zero, then 0x2f37dc / 0x2f37e0
        // +0x44 = vy, +0x40 = vx.
        if (step.wakeBody)
            host.wakeAnimationBody();
        host.setAnimationBodyVelocity((*step.bodyVelocity)[0], (*step.bodyVelocity)[1]);
    }
    // 0x2f3670..0x2f3678: +156 = the evaluated root's Z (advance stored it as the clock's rootHeight).
    host.setAnimationRootHeight(clock.rootHeight);
    // 0x2f367a..0x2f368a: root->setPosition(0, 0, 0) (vt+0xb4).
    host.setAnimationRootPosition(step.visualRootTranslation);
    return step.lastFrame;
}

RetailCharacterBoundAnimation::RetailCharacterBoundAnimation(RetailCharacter &c, RetailActorAnimationBinding &b,
                                                             RetailAnimationPoseEvaluator *p, b2Body *physicsBody)
    : character(c), binding(b), pose(p), body(physicsBody),
      root(const_cast<RetailActorSceneNode *>(static_cast<const RetailActorSceneNode *>(b.rootInstance()))) {
    if (&binding.boundClock() != &character.movementState().animation)
        throw std::logic_error("Character::updateAnimation: the AnimationInfo is not bound to this Character's clock.");
}
RetailAnimationClock &RetailCharacterBoundAnimation::animationClock() { return character.movementState().animation; }
bool RetailCharacterBoundAnimation::animationRootBound() { return root != nullptr; }
const CityAnimationChannel &RetailCharacterBoundAnimation::animationRootChannel(std::int32_t animation) {
    return binding.rootChannel(animation);
}
RetailAnimationPoseEvaluator *RetailCharacterBoundAnimation::animationPose() { return pose; }
bool RetailCharacterBoundAnimation::animationBodyPresent() { return body != nullptr; }
std::array<float, 16> RetailCharacterBoundAnimation::animationAbsoluteTransformation() {
    auto *scene = character.sceneNode();
    if (!scene)
        throw std::logic_error("Character::updateAnimation 0x2f35de: sceneNode (+16) getAbsoluteTransformation "
                               "(original NULL dereference).");
    return scene->root().absolute();
}
// OG-618: Character +0x38 / +0x3c (0x2f3784 / 0x2f378c), the Character's one stored direction.
std::array<float, 2> RetailCharacterBoundAnimation::animationStoredDirection() {
    return {character.facing[0], character.facing[1]};
}
void RetailCharacterBoundAnimation::wakeAnimationBody() { body->WakeUp(); }
void RetailCharacterBoundAnimation::setAnimationBodyVelocity(float x, float y) { body->SetLinearVelocity(b2Vec2(x, y)); }
// +156 (RetailCharacter keeps the combat reads of the same word).
void RetailCharacterBoundAnimation::setAnimationRootHeight(float z) { character.setHeight156(z); }
void RetailCharacterBoundAnimation::setAnimationRootPosition(const std::array<float, 3> &position) {
    root->setPosition(position);
}
