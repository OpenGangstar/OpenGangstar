#include "retail_character.h"

#include "retail_actor_graph.h"
#include "retail_actor_scene.h"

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

bool RetailCharacter::setAnimation(std::int32_t id, float speed, bool loop, bool rootMotion, bool directional) {
    if (!animation)
        throw std::logic_error("Character::setAnimation requires its bindAnimation0x2f23fd binding.");
    const auto selection = animation->select({id, speed, loop, rootMotion, directional},
                                             owners.host.inCinematic(), adapters->weapon);
    return selection == RetailAnimationSelection::accepted;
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

// ---------------------------------------------------------------- Update 0x2f405d
void RetailCharacter::update(std::int32_t elapsed) {
    RetailLevelObject::update(elapsed);
    // PhysicAttributes+8 -> PhysicInfo[0] buffer id (uint16) vs the int constant.
    if (std::int32_t(requirePhysics().selectedBuffer()) == owners.globals.deathWaterBuffer)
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
    if (movement.turning && turnToward(movement.turnDirection, movement.turnSpeed)) {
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
    // LevelObject::Stop0x316839 is an empty body.
    movement.movementFlags = (movement.movementFlags & 0xffffff00u) | 1;
    setAnimation(getSpecificAnimation(212), 1.f, false, false, false);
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
    // LevelObject::canGoToPoint0x317fb5 reads the actor position through
    // vt+0x30 and the PhysicAttributes index; the native steering actor takes
    // that position, the body's owner identity and the height pool index.
    auto &actor = requirePhysics().actor();
    const auto position = getPosition();
    RetailSteeringActor steering{actor.ownerState(), b2Vec2(position[0], position[1]),
                                 actor.heightController().groupIndex() - 1};
    RetailSteeringPoint hit{}, adjusted{};
    const auto d = movement.destinationCm;
    if (retailCanGoToPoint(actor.physicsWorld(), steering, {d[0], d[1], d[2]}, hit, adjusted)) {
        movement.destinationReachable = true;
        movement.adjustedDestinationCm = movement.destinationCm;
    } else {
        movement.destinationReachable = false;
        movement.adjustedDestinationCm = {adjusted.x, adjusted.y, adjusted.z};
    }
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
    const auto seat = retailActorQuaternionMultiply(retailSceneYawQuaternion(1.57079637f),
                                                    retailActorQuaternionFromMatrix(transform));
    if (!sceneNode())
        throw std::runtime_error("Character::initInVehicle requires its scene (original NULL deref).");
    sceneNode()->root().setRotation(seat); // sceneNode vt+0xac directly.
    float right, front;
    if (vehicleField()->isLowVehicle()) {
        right = 111.f;
        front = 11.f;
    } else {
        right = 118.f;
        front = 21.f;
    }
    const auto door = vehicleField()->leftDoorAbsolutePosition();
    const auto r = vehicleField()->getRight();
    const auto f = vehicleField()->getFront();
    const float x = (door[0] + r[0] * right) + f[0] * front;
    const float y = (door[1] + r[1] * right) + f[1] * front;
    auto *body = requirePhysics().actor().body();
    if (!body)
        throw std::runtime_error("Character::initInVehicle requires its collision body (original NULL deref).");
    body->SetXForm(b2Vec2(x / 100.f, y / 100.f), 0.f); // No refilter here.
    setAnimation(vehicleField()->seatedAnimation(), 1.f, false, false, false);
}

// ---------------------------------------------------------------- death / damage
void RetailCharacter::die(bool animate) {
    follow.reset();
    followKnown = false;
    if (!isPlayer() && lock().targets(*this))
        lock().setTarget(nullptr);
    if (animate && !isCurrentAnimation(86) && !isCurrentAnimation(162) && !isCurrentAnimation(175) &&
        !isCurrentAnimation(24) && !isCurrentAnimation(25) && !isCurrentAnimation(17) && !isCurrentAnimation(18) &&
        !isCurrentAnimation(19) && !isCurrentAnimation(20) && !isCurrentAnimation(21)) {
        if (!(movement.movementFlags & 0x08000000))
            setAnimation(175, 1.f, false, false, false);
        else
            setAnimation(86, 1.f, false, false, false);
        movement.movementFlags |= 0x2000;
    } else {
        movement.movementFlags |= 0x4000;
    }
    // shadowNode->getAbsolutePosition() (vt+0xb8): the cached absolute translation.
    const auto &m = requireShadow().absolute();
    owners.host.showBloodPuddle(*this, {m[12], m[13], m[14]});
    if (isPlayer())
        removeBloodPuddle();
    owners.host.recordDeath(*this);
}

void RetailCharacter::shooted(std::int32_t amount, RetailLevelObject *source) {
    if (isDying() || isCurrentAnimation(164) || isDead() || (movement.movementFlags & 0x10000))
        return;
    applyDamage(amount, source, false);
    if (!isPlayer()) {
        if (isDown())
            setAnimation(162, 1.f, false, false, false);
        else if (!(owners.random.lrand48() & 1))
            setAnimation(84, 1.f, false, false, false);
        else
            setAnimation(85, 1.f, false, false, false);
    }
    if (isPlayer())
        owners.host.playSound(129);
    if (!lock().targets(*this))
        return;
    lock();
    owners.host.activateLockBillboard();
}

void RetailCharacter::punched(std::int32_t animation, std::int32_t damage, RetailLevelObject *attacker) {
    if (movement.movementFlags & 0x10000)
        return;
    applyDamage(damage, attacker, true);
    auto behavior = [&] {
        if (!driverBehavior)
            throw std::logic_error("Character driverBehavior (+240) read before any write.");
        return *driverBehavior;
    };
    std::int32_t voice = -1;
    if (!isPlayer() && owners.random.lrand48() % 100 < 30) {
        switch (owners.random.lrand48() % 3) {
        case 0: voice = behavior() == 0 ? 245 : 242; break;
        case 1: voice = behavior() == 0 ? 231 : 238; break;
        case 2: voice = behavior() == 0 ? 240 : 237; break;
        }
    }
    auto play = [&](std::int32_t id) { owners.host.playSound(id); };
    switch (animation) {
    case 90:
    case 91:
        setAnimation(162, 1.f, false, false, false);
        if (isPlayer()) play(129);
        break;
    case 92:
        setAnimation(85, 1.f, false, false, false);
        if (isPlayer()) play(129);
        if (voice != -1) play(voice);
        break;
    case 93:
    case 94:
        setAnimation(84, 1.f, false, false, false);
        if (isPlayer()) play(151);
        if (voice != -1) play(voice);
        break;
    case 95:
        setAnimation(86, 1.f, false, false, false);
        if (isPlayer()) play(129);
        if (voice != -1) play(voice);
        break;
    case 144:
        setAnimation(83, 1.f, false, false, false);
        if (isPlayer()) play(151);
        if (voice != -1) play(voice);
        break;
    }
    switch (owners.random.lrand48() % 3) {
    case 0: play(152); break;
    case 1: play(128); break;
    case 2: play(139); break;
    }
    if (tableCategory() == 5) {
        owners.host.raiseNpcEvent(8, *this);
        const auto category = npcCategory428();
        if (category == 3)
            owners.host.raisePlayerEvent(category);
    }
    if (lock().targets(*this)) {
        lock();
        owners.host.activateLockBillboard();
    }
}

void RetailCharacter::hitByCar(std::int32_t direction, float speed, RetailLevelObject *source) {
    if (movement.movementFlags & 0x10000)
        return;
    std::int32_t damage = 0;
    if (speed < 50.f) {
        if (isPlayer())
            damage = static_cast<std::int32_t>(static_cast<float>(getMaxHealth()) / 3.f * 0.29999998f);
        else
            damage = static_cast<std::int32_t>(static_cast<float>(getMaxHealth()) * 0.29999998f);
        speed = 1.f;
    } else if (speed >= 50.f) {
        if (isPlayer())
            damage = static_cast<std::int32_t>(static_cast<float>(getMaxHealth()) / 3.f);
        else
            damage = static_cast<std::int32_t>(static_cast<float>(getMaxHealth()));
        speed = 2.f;
    }
    applyDamage(damage, source, true);
    switch (direction) {
    case 0: case 1: setAnimation(19, speed, false, true, false); break;
    case 2: setAnimation(18, speed, false, true, false); break;
    case 3: setAnimation(17, speed, false, true, false); break;
    case 6: case 7: setAnimation(20, speed, false, true, false); break;
    case 4: case 5: setAnimation(21, speed, false, true, false); break;
    default: break;
    }
    if (isPlayer()) {
        auto *player = owners.host.player();
        if (!player)
            throw std::runtime_error("Player disappeared between GetPlayer calls.");
        player->setPlayerHitByCar();
        owners.host.playSound(owners.random.lrand48() % 100 < 50 ? 151 : 129);
    } else {
        if (currentHealth <= 0)
            die(false);
        setNpcHitByCar(true);
    }
}
