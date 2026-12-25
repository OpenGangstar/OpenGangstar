#include "retail_npc.h"

#include "retail_actor_animation_host.h"
#include "retail_actor_graph.h"
#include "retail_actor_scene.h"
#include "retail_player_object.h"
#include "retail_vehicle.h"
#include "world_host_gs3d.h"

#include <cmath>
#include <stdexcept>
#include <string>

// retail_npc_path host bound to THIS NPC's live virtual operations.
struct RetailNpc::PathHost final : RetailNpcPathHost {
    RetailNpc &npc;
    explicit PathHost(RetailNpc &n) : npc(n) {}
    RetailNpcRandomPosition &physicAttributes() override { return npc.npcOwners.host.randomPosition(npc); }
    RetailNpcPathPoint getPosition() override { return npc.getPosition(); } // vt+0x30
    void goToLocation(const RetailNpcPathPoint &p) override { npc.goToLocation(p); }
    void goToIdle() override { npc.goToIdle(); }
};

RetailNpc::RetailNpc(RetailNpcWorld &world)
    : RetailCharacter(world.character), npcOwners(world), pathHost(std::make_unique<PathHost>(*this)) {
    // NPC(int)0x2fe3c9 stores: +296..+304 = 0, weapon/targeting/+316/+320 = 0,
    // activePath/activeWaypoint/+340/+344/waitDuration = 0, waitElapsed = -1,
    // flags356 = 0, +360..+380 = 0, +384 = 1, +388 = 0, +396/+400 = 0,
    // +432 = 10, +436 = 1, pathToFollow = 0, currentWaypoint = -1 (rsbs at
    // 0x2fe42e precedes the 0x2fe492 store), +448 = 0, +452 = 0.
    path.pathToFollow = nullptr;
    path.activePath = nullptr;
    path.activeWaypoint = 0;
    path.currentWaypoint = -1;
}

RetailNpc::~RetailNpc() {
    try {
        // 0x2fdb86..0x2fdb9e: +308 non-NULL -> s_gom vt+0xc RemoveAndDestroy(weapon) (the unlinked
        // Weapon createWeapon 0x33172d produced; see RetailWorldNpcHost::removeAndDestroy).
        if (weapon)
            npcOwners.host.removeAndDestroy(*weapon);
        weapon = nullptr;
        RetailNpc::clean(); // 0x2fdba6: original D2 calls NPC::clean directly.
    } catch (const std::exception &e) {
        retailTeardownAbort("NPC D2 0x2fdb79", e.what());
    }
    // Native lifetime only (OG-161): a binding this NPC grabbed must not keep
    // referencing the clock that dies with it (the pool record outlives NPCs).
    // No Character clear here (OG-164): NPC D2 0x2fdb78 runs clean and
    // ~Character, whose ~LevelObject calls LevelObject::dropSceneNode directly
    // (0x317330), never NPC::dropSceneNode, so +164/+176 are not zeroed.
    if (pooledAnimation)
        pooledAnimation->binding->rebind(pooledAnimation->clock, pooledAnimation->flags);
}

const RetailPhysicsOwnerState *RetailNpc::physicsOwner() const {
    auto *physics = characterPhysics();
    return physics && &physics->actor().ownerState() == &npcPhysicsIdentity ? &npcPhysicsIdentity : nullptr;
}

std::int32_t RetailNpc::requireCategory428() {
    if (!category428)
        throw std::logic_error("NPC word 428 read before Load wrote it (unwritten by the ctor).");
    return *category428;
}
std::int32_t RetailNpc::npcCategory428() { return requireCategory428(); }

// OG-200 (K23): ContactListener::Add 0x320351 / Persist 0x31d7a1 read +428 and NPC::getPathToFollow
// 0x2fd4f8 (ldr r0, [r0, #0x1b8]) when they ask; +356 and +296 are the record's own fields
// (contactRecord), so the listener's writes are this NPC's state.
RetailContactNpcState &RetailNpc::contactState() {
    contactRecord.state428 = requireCategory428();
    contactRecord.hasPathToFollow = path.pathToFollow != nullptr;
    return contactRecord;
}

void RetailNpc::setPlayerHitByCar() {
    throw std::logic_error("PlayerTest byte 384 is Player-only; an NPC is never GetPlayer().");
}

std::shared_ptr<RetailNpcVehicle> RetailNpc::npcVehicle(const std::shared_ptr<RetailCharacterVehicle> &v) const {
    if (!v)
        return nullptr;
    auto npc = std::dynamic_pointer_cast<RetailNpcVehicle>(v);
    if (!npc)
        throw std::logic_error("NPC vehicle operations require a RetailNpcVehicle.");
    return npc;
}

b2Body &RetailNpc::requireBody() {
    auto *physics = characterPhysics();
    auto *body = physics ? physics->actor().body() : nullptr;
    if (!body)
        throw std::runtime_error("NPC::Update requires its collisionBody (original NULL deref).");
    return *body;
}

void RetailNpc::setLastHitVehicle(const std::shared_ptr<RetailNpcVehicle> &v) {
    lastHit = v;
    lastHitKnown = bool(v);
}
std::shared_ptr<RetailNpcVehicle> RetailNpc::lastHitVehicle() const {
    if (!lastHitKnown)
        return nullptr;
    auto live = lastHit.lock();
    if (!live)
        throw std::runtime_error("NPC lastHitVehicle expired without its lifecycle clear.");
    return live;
}
RetailPhysicsOwnerState *RetailNpc::lastHitVehicleIdentity() {
    const auto view = lastHitVehicle(); // Character +196
    if (!view)
        return nullptr;
    auto *vehicle = dynamic_cast<RetailVehicle *>(&view->levelObject());
    if (!vehicle)
        throw std::logic_error("NPC Character +196 names a RetailNpcVehicle whose LevelObject is not a Vehicle.");
    return &vehicle->ownerIdentity();
}
void RetailNpc::clearLastHitVehicle() {
    lastHit.reset();
    lastHitKnown = false;
}
RetailPhysicsOwnerState *&RetailNpc::lastHitVehicleWord() {
    throw std::logic_error("NPC Character +196 is its K20 view (RetailNpc::lastHitVehicle / lastHitVehicleIdentity / "
                           "clearLastHitVehicle), not the RetailCharacter word.");
}
void RetailNpc::setAvoidVehicle(const std::shared_ptr<RetailNpcVehicle> &v) {
    avoid = v;
    avoidKnown = bool(v);
}
std::shared_ptr<RetailNpcVehicle> RetailNpc::avoidVehicle() const {
    if (!avoidKnown)
        return nullptr;
    auto live = avoid.lock();
    if (!live)
        throw std::runtime_error("NPC +320 vehicle expired without its lifecycle clear.");
    return live;
}

// ---------------------------------------------------------------- Load / WarmUp / init
void RetailNpc::load(RetailNpcRecord data, RetailLevelObjectFactory &gameFactory) {
    RetailLevelObject::load(std::move(data.basic), gameFactory);
    const auto &u = data.unknown72; // [i] is record offset 72 + 4*i.
    category428 = u[0];
    setMaxHealth(u[6]);
    setHealth(u[6]);
    setAnimationContext(u[1]);
    setDriverBehavior(u[5]);
    weaponType = u[10];
    cashDrop = u[2];
    faction = u[4];
    unknown404 = u[8];
    unknown408 = u[7];
    unknown412 = u[3];
    searchRadiusSquared = static_cast<float>(u[9]);
    if (world().tables.poolId[cachedMetatype()] == RetailLevelObjectTables::noPool) {
        // bindAnimation(.., NULL) and getSceneNodeFromUID0x273021 dereference
        // the scene (the latter loads this->vtable at 0x273024 unconditionally).
        if (!sceneNode())
            throw std::runtime_error("NPC::Load without a scene (original NULL deref).");
        // OG-157: bindAnimation("Bip01-node", AnimationInfo +164, NULL) over
        // this NPC's own scene and clock, then the two hand lookups and SetColor.
        animationSceneHost = sceneOperations(*sceneNode());
        ownAnimation = bindAnimation(*animationSceneHost, movementState().animation, movementState().movementFlags);
        attachAnimation(*ownAnimation, bindingNode(*sceneNode(), ownAnimation->shadowInstance(), true));
        attachSkinMesh(bindingNode(*sceneNode(), ownAnimation->meshInstance(), false));
        leftHand = animationSceneHost->findNodeByUID("l_h_weapon-node");
        rightHand = animationSceneHost->findNodeByUID("r_h_weapon-node");
        // SColor(255,63,63,63), Color3.
        animationSceneHost->setColor(animationSceneHost->actorInstance(), 0xff3f3f3fu, 3);
    }
}

std::unique_ptr<RetailActorAnimationSceneHost> RetailNpc::sceneOperations(RetailActorScene &scene) {
    auto host = npcOwners.host.animationScene(*this, scene);
    if (!host)
        throw std::logic_error("NPC bindAnimation requires the scene's genuine animation scene operations.");
    return host;
}

// Character::bindAnimation0x2f23fd: the existing RetailActorAnimationBinding
// (constructAnimator(./anim_ingame.bdae), the first-timeline retain with the
// fists sequence, setTimelineCtrl(NULL), onBind, drop, the root and
// shadow-node lookups, shadow layer/colours/flags, root addChild and FindAMesh)
// over the Character's application catalogue (anim_ingame).
std::unique_ptr<RetailActorAnimationBinding> RetailNpc::bindAnimation(RetailActorAnimationSceneHost &scene,
                                                                      RetailAnimationClock &clock,
                                                                      std::uint32_t &flags) {
    const auto *globals = characterWorld().globals.animation;
    if (!globals)
        throw std::logic_error("Character::bindAnimation requires the application animation globals (anim_ingame).");
    return std::make_unique<RetailActorAnimationBinding>(globals->catalog(), scene, clock, flags, "Bip01-node");
}

// The binding's identities are actual RetailActorSceneNode addresses (the
// scene-operations contract). The shadow has already left the scene's own
// node list: bindAnimation's root addChild moved its subtree to the global root.
RetailActorSceneNode &RetailNpc::bindingNode(RetailActorScene &scene, const void *identity, bool shadowSubtree) {
    if (!identity)
        throw std::logic_error("NPC bindAnimation identity is NULL.");
    if (shadowSubtree)
        return *const_cast<RetailActorSceneNode *>(static_cast<const RetailActorSceneNode *>(identity));
    for (const auto &owned : scene.nodes())
        if (owned.get() == identity)
            return *owned;
    throw std::logic_error("NPC bindAnimation identity is not a node of its scene.");
}

void RetailNpc::warmUp() {
    RetailLevelObject::warmUp();
    const auto pool = world().tables.poolId[cachedMetatype()];
    if (pool != RetailLevelObjectTables::noPool)
        world().pools.manage(pool, this, 6);
}

// NPC::setupSceneNode0x2fd8bd (OG-157), reached by SceneNodeManager::manage
// for every unmanaged node of the NPC's pool (count 6 from WarmUp).
void RetailNpc::setupSceneNode(int poolID, RetailActorScene &scene, int count, void **parameters) {
    RetailLevelObject::setupSceneNode(poolID, scene, count, parameters); // 0x316845 (empty)
    // The original stores 6 words whatever the count (checked native domain).
    if (!parameters || count < 6)
        throw std::logic_error("NPC::setupSceneNode stores 6 parameter words.");
    auto record = std::make_unique<RetailNpcPooledAnimation>();
    record->scene = sceneOperations(scene);
    record->binding = bindAnimation(*record->scene, record->clock, record->flags);
    auto &ops = *record->scene;
    ops.setColor(ops.actorInstance(), 0xff3f3f3fu, 3); // SColor(255,63,63,63), Color3
    parameters[0] = record->binding.get();
    parameters[1] = const_cast<void *>(record->binding->rootInstance());
    parameters[2] = const_cast<void *>(record->binding->meshInstance());
    parameters[3] = const_cast<void *>(record->binding->shadowInstance());
    parameters[4] = const_cast<void *>(ops.findNodeByUID("l_h_weapon-node"));
    parameters[5] = const_cast<void *>(ops.findNodeByUID("r_h_weapon-node"));
    npcOwners.globals.pooledAnimations.push_back(std::move(record));
}
// NPC::grabSceneNode0x2fd949 (OG-161). The original dereferences the words
// (NULL when the base returned an existing scene or there is no pool) and the
// shadow (setVisible), which reject here.
RetailActorScene *RetailNpc::grabSceneNode(std::int32_t, void ***) {
    void **parameters = nullptr;
    auto *node = RetailLevelObject::grabSceneNode(6, &parameters);
    if (!parameters)
        throw std::runtime_error("NPC::grabSceneNode without pool parameters (original NULL dereference).");
    // unknown164Pointer = words[0], unknown168Pointer = words[1]: the pool
    // node's AnimationInfo, which now animates through THIS NPC's clock/flags.
    RetailNpcPooledAnimation *record = nullptr;
    for (const auto &candidate : npcOwners.globals.pooledAnimations)
        if (candidate->binding.get() == parameters[0])
            record = candidate.get();
    if (!record)
        throw std::logic_error("NPC::grabSceneNode word 0 is not a pooled NPC AnimationInfo.");
    auto &binding = *record->binding;
    if (binding.rootInstance() != parameters[1])
        throw std::logic_error("NPC::grabSceneNode word 1 is not the AnimationInfo root.");
    binding.rebind(movementState().animation, movementState().movementFlags);
    pooledAnimation = record;
    skinMesh = static_cast<RetailActorSceneNode *>(parameters[2]);
    auto *shadow = static_cast<RetailActorSceneNode *>(parameters[3]);
    if (!shadow) // shadowNode->setVisible(true) at 0x2fd97a.
        throw std::runtime_error("NPC::grabSceneNode without a shadow (original NULL dereference).");
    attachAnimation(binding, *shadow);
    shadow->setVisible(true);
    leftHand = parameters[4];
    rightHand = parameters[5];
    return node;
}

// NPC::dropSceneNode0x2fdbc5 (OG-161): LevelObject::dropSceneNode, then
// unknown164/168, skinMesh, shadowNode, rightHand and leftHand = 0 (OG-164:
// +164/+168/+176 through Character::detachAnimation, unconditionally as the
// original stores). Native adaptation: the binding returns to its record's
// dormant clock/flags, so a pool node released by this NPC never drives this
// NPC's clock.
void RetailNpc::dropSceneNode() {
    RetailLevelObject::dropSceneNode();
    if (pooledAnimation) {
        pooledAnimation->binding->rebind(pooledAnimation->clock, pooledAnimation->flags);
        pooledAnimation = nullptr;
    }
    detachAnimation();
    skinMesh = nullptr;
    rightHand = nullptr;
    leftHand = nullptr;
}
// ---- OG-272: NPC::OnDespawn 0x2fee69 / NPC::disable 0x2fec29 (bodies below, world_host_gs3d.h).
namespace {
// The callees over one NPC: its own words (through the NPC's public operations and the +332 / +336
// path words its member functions hand over) and its owners (RetailNpcHost, the Character host's
// EventManager / GetPlayer, the GameObjectManager lists and LevelObject::s_type).
struct NpcDespawnCallees final : RetailNpcDespawnCallees {
    RetailNpc &npc;
    RetailNpcHost &host;
    RetailCharacterHost &characters;
    RetailLevelObjectWorld &level;
    RetailNpcPathState &path;
    NpcDespawnCallees(RetailNpc &n, RetailNpcHost &h, RetailCharacterHost &c, RetailLevelObjectWorld &l,
                      RetailNpcPathState &p)
        : npc(n), host(h), characters(c), level(l), path(p) {}

    static RetailLevelObject &object(RetailGs3dObject o) {
        auto *value = dynamic_cast<RetailLevelObject *>(o);
        if (!value)
            throw std::logic_error("NPC::OnDespawn / NPC::disable: a GameObjectManager list-0 entry that is not a "
                                   "LevelObject.");
        return *value;
    }
    static RetailCharacter &character(RetailGs3dObject o) {
        auto *value = dynamic_cast<RetailCharacter *>(o);
        if (!value)
            throw std::logic_error("NPC::OnDespawn / NPC::disable: an s_type 5 object that is not a Character "
                                   "(+260 read, vt+0xdc SetTarget).");
        return *value;
    }
    RetailCharacter &player() {
        auto *value = characters.player();
        if (!value)
            throw std::logic_error("NPC::OnDespawn 0x2feef0 / NPC::disable 0x2fecbe: PlayerTest::GetPlayer() is NULL "
                                   "(the original dereferences +264).");
        return *value;
    }

    bool isEnabled() override { return npc.enabled(); } // LevelObject::isEnabled 0x31683d
    bool hasWeapon() override { return npc.RetailNpc::getWeapon() != nullptr; }
    void removeAndDestroyWeapon() override { host.removeAndDestroy(*npc.RetailNpc::getWeapon()); }
    void clearWeapon() override { npc.setWeaponObject(nullptr); }
    std::uint32_t &flags356() override { return npc.flags356Word(); }
    void raiseNpcEvent(std::int32_t state) override { characters.raiseNpcEvent(state, npc); }
    void tagForKill(bool value) override { npc.tagForKill(value); }
    void taggedKilled() override { host.taggedKilled(); }
    void removeAI() override { host.removeAI(npc); }
    void clearPathToFollow() override { npc.setPathToFollow(nullptr); }
    void clearActivePath() override {
        path.activePath = nullptr; // +332
        path.activeWaypoint = 0;   // +336
    }
    void characterOnDespawn() override { npc.RetailCharacter::onDespawn(); }
    void characterDisable() override { npc.RetailCharacter::disable(); }
    RetailGs3dObject firstObject() override { return level.gom.first(0); }
    RetailGs3dObject nextObject(RetailGs3dObject o) override { return o->next(); }
    std::int32_t category(RetailGs3dObject o) override { return level.tables.category[object(o).cachedMetatype()]; }
    bool targetsSelf(RetailGs3dObject o) override { return character(o).target().refersTo(npc); }
    void clearTarget(RetailGs3dObject o) override { character(o).setTarget(nullptr); } // vt+0xdc
    bool getPlayer() override { return characters.player() != nullptr; }
    bool playerTargetsSelf() override { return player().target().refersTo(npc); }
    // PlayerTest's Character vtable slot 0xdc is Character::SetTarget 0x2f147d (the raw +260 store).
    void playerClearTargetRaw() override { player().RetailCharacter::setTarget(nullptr); }
    void playerSetTargetNull() override {
        auto *value = dynamic_cast<RetailPlayerObject *>(&player());
        if (!value)
            throw std::logic_error("PlayerTest::_SetTarget 0x301261: the Player is not a RetailPlayerObject.");
        value->setPlayerTarget(nullptr, true);
    }
};

// 0x2feeb4..0x2feee6 / 0x2fec82..0x2fecb4: every list-0 object of s_type 5 whose Character +260 is
// this NPC gets vt+0xdc SetTarget(NULL) (the +0xc next link is read after the call); then
// PlayerTest::GetPlayer() +264 == this: (player + 4) vt+0xdc SetTarget(NULL), then
// PlayerTest::_SetTarget(NULL, true).
void clearTargetsOfSelf(RetailNpcDespawnCallees &c) {
    for (auto *object = c.firstObject(); object; object = c.nextObject(object))
        if (c.category(object) == 5 && c.targetsSelf(object))
            c.clearTarget(object);
    if (!c.getPlayer())
        throw std::logic_error("NPC::OnDespawn 0x2feef0 / NPC::disable 0x2fecbe: PlayerTest::GetPlayer() is NULL "
                               "(the original dereferences +264).");
    if (c.playerTargetsSelf()) {
        c.playerClearTargetRaw();
        c.playerSetTargetNull();
    }
}
} // namespace

// NPC::OnDespawn 0x2fee69.
void retailNpcOnDespawn(RetailNpcDespawnCallees &c) {
    if (c.hasWeapon())              // 0x2fee74 +308
        c.removeAndDestroyWeapon(); // 0x2fee90 s_gom vt+0xc
    c.clearWeapon();                // 0x2fee94 / 0x2fef0a
    if (c.flags356() & 0x200u) {    // 0x2fee98
        c.raiseNpcEvent(19);        // 0x2fef2c EvNPC {16, 19, this}
        c.flags356() &= ~0x200u;    // 0x2fef3c (re-read)
    }
    c.characterOnDespawn(); // 0x2fee9e
    clearTargetsOfSelf(c);
}

// NPC::disable 0x2fec29.
void retailNpcDisable(RetailNpcDespawnCallees &c) {
    if (!c.isEnabled()) // 0x2fec32
        return;
    std::uint32_t flags = c.flags356(); // 0x2fec3e
    if (flags & 0x200u) {
        c.raiseNpcEvent(19); // 0x2fecf6 EvNPC {16, 19, this}
        flags = c.flags356() & ~0x200u;
        c.flags356() = flags; // 0x2fed08
    }
    if (flags & 0x100000u) { // 0x2fec44 / 0x2fed0a
        c.tagForKill(false); // 0x2fecce
        c.taggedKilled();    // 0x2fecd6
    }
    c.removeAI();          // 0x2fec50
    c.clearPathToFollow(); // 0x2fec58
    c.clearActivePath();   // 0x2fec62 / 0x2fec68
    c.characterDisable();  // 0x2fec6c
    clearTargetsOfSelf(c);
}

void RetailNpc::onDespawn() {
    NpcDespawnCallees callees(*this, npcOwners.host, characterWorld().host, world(), path);
    retailNpcOnDespawn(callees);
}
void RetailNpc::disable() {
    NpcDespawnCallees callees(*this, npcOwners.host, characterWorld().host, world(), path);
    retailNpcDisable(callees);
}

void RetailNpc::setWeapon(std::int32_t type) {
    weaponType = type;
    if (weapon && weapon->weaponType() != 0) {
        npcOwners.host.removeAndDestroy(*weapon);
        weapon = nullptr;
    }
    if (!weapon) {
        weapon = npcOwners.host.createWeapon(0);
        if (!weapon)
            throw std::runtime_error("WeaponManager::createWeapon returned NULL (original dereferences it).");
        world().gom.addGameObjectOfType(npcOwners.host.weaponCategory(*weapon));
    }
}

void RetailNpc::init() {
    RetailCharacter::init(); // Direct call.
    if (!weaponType)
        throw std::logic_error("NPC weaponType (+392) read before Load wrote it.");
    setWeapon(*weaponType);
    if ((flags() & 1) || (flags() & 0x80))
        npcOwners.host.initPhysic(*this);
    // Virtual vt+0xa0 (Character::setAnimation0x2f1d91): pooled NPCs have no
    // bound animator here; the interval comes from Character::s_timelineController.
    setAnimation(getSpecificAnimation(165), 1.f, true, false, false);
    targetingCharacter = nullptr; // +312
    lastHit.reset();
    lastHitKnown = false;
    movementState().movementFlags = 0;
    waitDuration = 0;
    unknown340 = 0;
    unknown344 = 0;
    waitElapsed = -1;
    flags356 = 0;
    runOrderWaits = false;
}

void RetailNpc::enable() {
    RetailCharacter::enable();
    flags356 = 0;
    runOrderWaits = false;
    setHealth(maxHealthField());
    if (!weaponType)
        throw std::logic_error("NPC weaponType (+392) read before Load wrote it.");
    setWeapon(*weaponType);
}

void RetailNpc::clean() {
    npcOwners.host.removeAI(*this);
    cleanTimer = -5000;
    if (sceneNode()) {
        npcOwners.host.setAlpha(*sceneNode(), 255, 0);
        npcOwners.host.setMaterialType(*sceneNode(), 0);
    }
    RetailCharacter::clean();
    flags356 = 0;
    runOrderWaits = false;
    avoid.reset();
    avoidKnown = false;
}

void RetailNpc::die(bool animate) { npcOwners.host.die(*this, animate); }

// ---------------------------------------------------------------- simple slots
RetailNpc::Point RetailNpc::getPosition() {
    if ((movementState().movementFlags & 0x400) && !(flags() & 2)) {
        auto v = vehicleFieldValue(); // Direct +188 read, unchecked in the original.
        if (!v)
            throw std::runtime_error("NPC::GetPosition in-vehicle without a vehicle (original NULL deref).");
        return v->getPosition();
    }
    return RetailLevelObject::getPosition();
}

bool retailNpcIsCopMetatype(std::int32_t metatype) {
    switch (metatype) {
    case 48: case 49: case 111: case 161: case 162: return true;
    default: return false;
    }
}

std::int32_t retailNpcCopAlertSound(std::int32_t draw) {
    switch (draw % 5) {
    case 2: return 79;
    case 4: return 64;
    case 0: return 97;
    default: return -1;
    }
}

bool RetailNpc::isCop() { return retailNpcIsCopMetatype(metatype()); }

void RetailNpc::stop() {
    characterStop();
    flags356 &= ~3u;
    runOrderWaits = false;
}

// The original's +356 bits: 1 walks, 2 runs, 4 follows a path, 0x40 attacks, 0x800 and 0x2000 goes to a car (goToVehicle). On a
// path (0x30029a) and to a car (0x300178) NPC::Update sends him on by itself. A target alone does not make him busy: the car that knocked him down becomes his target
// (notifyAttacked 0x2fed45), and a scripted man's AI has no answer to that.
bool RetailNpc::isOnErrand() {
    return name() && (flags356 & 3u) && !(flags356 & 0x2844u);
}

void RetailNpc::runToLocation(const Point &point) {
    if (isDead())
        return;
    flags356 = (flags356 & 0xffffbfe2u) | 2;
    setDestination(point, 100);
    characterRunToLocation(point); // loses the order while he is down: update() gives it again (OG-743)
}

void RetailNpc::walkToLocation(const Point &point) {
    if (isDead())
        return;
    flags356 = (flags356 & 0xffffbfe1u) | 1;
    runOrderWaits = false;
    setDestination(point, 100);
    characterWalkToLocation(point);
}

void RetailNpc::goToLocation(const Point &point) {
    if (flags356 & 0x8000u)
        runToLocation(point);
    else
        walkToLocation(point);
}

void RetailNpc::setPathToFollow(const RetailNpcPath *p) { setRetailNpcPath(path, flags356, p); }
void RetailNpc::loopPathToFollow(bool loop) { loopRetailNpcPath(flags356, loop); }
void RetailNpc::goToNextPoint(bool repeat) { goToNextRetailNpcPoint(path, flags356, *pathHost, repeat); }

void RetailNpc::wait(std::int32_t duration) {
    if (isDead())
        return;
    setAnimation(getSpecificAnimation(165), 1.f, true, false, false);
    waitElapsed = 0;
    waitDuration = duration;
    flags356 = (flags356 & ~0x17u) | 8;
}

void RetailNpc::switchAnim() {
    npcOwners.host.switchAnimation(*this);
    if (isCurrentAnimation(83) || isCurrentAnimation(84) || isCurrentAnimation(85)) {
        if (flags356 & 0x40u)
            npcOwners.host.goToCombatIdle(*this);
        else if (flags356 & 4u)
            setAnimation(getSpecificAnimation(165), 1.f, true, false, false);
    } else if (isCurrentAnimation(96)) {
        setAnimation(getSpecificAnimation(165), 1.f, true, false, false);
    }
}

void RetailNpc::tagForKill(bool tagged) {
    if (tagged) {
        // showHighlight(0): LevelObject::showHighlight 0x316d09's icon path (OG-282).
        flags356 |= 0x100000u;
        setFlags(flags() | 4);
        npcOwners.host.displayOnMinimap(*this, true, true);
        showHighlight(0);
    } else {
        flags356 &= ~0x100000u;
        npcOwners.host.displayOnMinimap(*this, false, true);
        showHighlight(-1);
    }
}

// ---------------------------------------------------------------- damage / hit
void RetailNpc::notifyAttacked(RetailLevelObject *source) {
    if (source)
        setTarget(source->shared_from_this()); // vt+0xdc
    characterWorld().host.raiseNpcEvent(9, *this);
}

void RetailNpc::applyDamage(std::int32_t amount, RetailLevelObject *source, bool) {
    if (flags() & 4u) {
        setHealth(healthField() - amount);
        notifyAttacked(source);
    }
}

void RetailNpc::setNpcHitByCar(bool hit) {
    if (hit) {
        flags356 |= 0x400u;
        setVehicle(nullptr); // vt+0xb8
        npcOwners.host.recordRanOverPed();
    } else if (flags356 & 0x400u) {
        characterWorld().host.raiseNpcEvent(21, *this);
        flags356 &= ~0x400u;
    }
}

void RetailNpc::setTarget(const std::shared_ptr<RetailTargetEntity> &object) {
    auto &owners = characterWorld();
    auto riding = [](RetailCharacter &c) { return (c.flags240() & 0x400u) && c.getVehicle(); };
    if (isCop() && !riding(*this) && target().knownNull() && object) {
        const std::int32_t sound = retailNpcCopAlertSound(static_cast<std::int32_t>(owners.random.lrand48()));
        if (sound != -1)
            owners.host.playSound(sound);
    }
    RetailCharacter::setTarget(object); // +260 raw store
    if (!(flags356 & 0x2800u))
        return;
    if (!object) {
        flags356 &= ~0x2800u;
        return;
    }
    auto *player = owners.host.player();
    bool clear = false;
    if (player && object.get() == static_cast<RetailTargetEntity *>(player)) {
        auto *again = owners.host.player();
        if (!again)
            throw std::runtime_error("Player disappeared between GetPlayer calls.");
        if (!riding(*again))
            clear = true;
    }
    if (!clear && object->levelCategory() == 5) {
        auto *c = dynamic_cast<RetailCharacter *>(object.get());
        if (!c)
            throw std::logic_error("Category-5 target must be a Character.");
        if (!riding(*c))
            clear = true;
    }
    if (clear)
        flags356 &= ~0x2800u;
}

// ---------------------------------------------------------------- vehicles (OG-560: retail_npc.h)
void retailNpcGoToVehicle(RetailNpcVehicleApproach &npc, const std::shared_ptr<RetailNpcVehicle> &value, bool left,
                          bool run, bool force, bool flag) {
    if (npc.isDead()) // 0x2fe186 vt+0x54
        return;
    std::uint32_t &flags356 = npc.flags356();
    flags356 &= 0xffffbfe0u; // 0x2fe194
    flags356 |= run ? 2u : 1u;
    if (force) {
        flags356 |= 0x800u;
        flags356 &= ~0x2000u; // 0x2fe1b6 & 0xffffdfff
    }
    if (flag)
        flags356 |= 0x2000u;
    if (npc.vehicleIs(value) || !value) // 0x2fe1d0 / 0x2fe1d4
        return;
    npc.setVehicle(value); // 0x2fe1e2 vt+0xb8
    auto v = npc.vehicle();
    if (!v)
        throw std::runtime_error("NPC::goToVehicle door read without a vehicle (original NULL deref).");
    const void *door = left ? v->leftDoor() : v->rightDoor(); // +316 / +320
    npc.setEntryDoor(door);                                   // +192
    npc.setDestination(v->doorAbsolutePosition(door), 100);   // 0x2fe208
    const auto adjusted = npc.adjustedDestination();          // +104 copy
    if (run)
        npc.runToLocation(adjusted); // 0x2fe222
    else
        npc.walkToLocation(adjusted); // 0x2fe248
}

void retailNpcReapproachVehicle(RetailNpcVehicleApproach &npc) {
    std::uint32_t &flags356 = npc.flags356();
    if (flags356 & 0x800u) { // 0x30017e
        if (auto previous = npc.vehicle()) {
            npc.clearVehicleField(); // 0x30018e
            npc.goToVehicle(previous, npc.entryDoor() == previous->leftDoor(), (flags356 & 2u) != 0, true, false);
        } else {
            flags356 &= ~0x800u;
        }
    }
    if (flags356 & 0x2000u) { // 0x3001c0
        if (auto previous = npc.vehicle()) {
            npc.clearVehicleField(); // 0x3001d0
            npc.goToVehicle(previous, npc.entryDoor() == previous->leftDoor(), (flags356 & 2u) != 0, false, true);
        } else {
            flags356 &= ~0x2000u;
        }
    }
}

namespace {
// The shared arrival of both bits: the nearest door's x / y (two door reads) at the NPC's z, then enterVehicle.
void npcSeatAtNearestDoor(RetailNpcVehicleApproach &npc, RetailNpcVehicle &again, bool getIn, bool waitForDoor) {
    const auto *door = again.nearestDoorDummy(npc.position());
    const auto a = again.doorAbsolutePosition(door);
    const auto b = again.doorAbsolutePosition(door);
    const auto p = npc.position();
    npc.setPosition({a[0], b[1], p[2]}); // vt+0x40
    const auto left = npc.vehicle();
    npc.enterVehicle(left && door == left->leftDoor(), getIn, waitForDoor);
}
} // namespace

bool retailNpcArriveAtVehicle(RetailNpcVehicleApproach &npc) {
    std::uint32_t &flags356 = npc.flags356();
    if (flags356 & 0x800u) {
        auto v = npc.vehicle();
        if (v && !v->explosionFlag() && !v->explosionFinished()) {
            bool clearBit = true;
            if (v->getSpeed() <= 10.f) {
                if (auto again = npc.vehicle())
                    npcSeatAtNearestDoor(npc, *again, true, false);
            } else if (npc.vehicle()) {
                clearBit = false;
            }
            if (clearBit)
                flags356 &= ~0x800u;
        } else {
            flags356 &= ~0x800u;
        }
        return true;
    }
    if (flags356 & 0x2000u) {
        bool clearBit = true;
        if (auto v = npc.vehicle()) {
            if (v->getSpeed() <= 10.f) {
                if (auto again = npc.vehicle())
                    npcSeatAtNearestDoor(npc, *again, false, true);
            } else if (npc.vehicle()) {
                clearBit = false;
            }
        }
        if (clearBit)
            flags356 &= ~0x2000u;
        return true;
    }
    return false;
}

// The canonical NPC as the OG-560 vehicle approach reads it (its own words and self calls).
struct RetailNpc::VehicleApproach final : RetailNpcVehicleApproach {
    explicit VehicleApproach(RetailNpc &npc) : npc(npc) {}
    bool isDead() override { return npc.isDead(); }
    std::uint32_t &flags356() override { return npc.flags356; }
    std::shared_ptr<RetailNpcVehicle> vehicle() override { return npc.npcVehicle(npc.vehicleFieldValue()); }
    bool vehicleIs(const std::shared_ptr<RetailNpcVehicle> &value) override {
        return npc.vehicleFieldValue() == std::static_pointer_cast<RetailCharacterVehicle>(value);
    }
    void setVehicle(const std::shared_ptr<RetailNpcVehicle> &value) override { npc.setVehicle(value); }
    void clearVehicleField() override { npc.storeVehicleField(nullptr); }
    const void *entryDoor() override { return npc.entryDoor; }
    void setEntryDoor(const void *door) override { npc.entryDoor = door; }
    void setDestination(const Point &p, std::int32_t limit) override { npc.setDestination(p, limit); }
    Point adjustedDestination() override { return npc.movementState().adjustedDestinationCm; }
    void runToLocation(const Point &p) override { npc.characterRunToLocation(p); }
    void walkToLocation(const Point &p) override { npc.characterWalkToLocation(p); }
    Point position() override { return npc.getPosition(); }
    void setPosition(const Point &p) override { npc.setPosition(p); }
    void goToVehicle(const std::shared_ptr<RetailNpcVehicle> &v, bool left, bool run, bool force, bool flag) override {
        npc.goToVehicle(v, left, run, force, flag); // vt+0xe0
    }
    void enterVehicle(bool left, bool getIn, bool waitForDoor) override {
        npc.npcOwners.host.enterVehicle(npc, left, getIn, waitForDoor);
    }
    RetailNpc &npc;
};

void RetailNpc::goToVehicle(const std::shared_ptr<RetailNpcVehicle> &value, bool left, bool run, bool force,
                            bool flag) {
    runOrderWaits = false;
    VehicleApproach approach(*this);
    retailNpcGoToVehicle(approach, value, left, run, force, flag);
}

bool RetailNpc::isUnderCar() {
    auto v = lastHitVehicle();
    if (!v)
        return false;
    const auto c = v->collisionRect(50.f);
    const auto pos = getPosition();
    auto side = [&](const Point &a, const Point &b) {
        const float dX = pos[0] - a[0], dY = pos[1] - a[1];
        const float eX = b[0] - a[0], eY = b[1] - a[1];
        return dY * eX - eY * dX;
    };
    if (side(c[0], c[1]) < 0.f) return false;
    if (side(c[1], c[2]) < 0.f) return false;
    if (side(c[2], c[3]) < 0.f) return false;
    return !(side(c[3], c[0]) < 0.f);
}

void RetailNpc::updateCarPosIfUnderWheel() {
    auto v = lastHitVehicle();
    if (!v)
        return;
    if (!skinMesh)
        throw std::runtime_error("UpdateCarPosIfUnderWheel requires the bound skin mesh (original NULL deref).");
    const auto box = skinMesh->transformedBoundingBox(); // vt+0x34, read once
    const auto &mn = box[0], &mx = box[1];
    for (std::size_t i = 0; i < 4; ++i) {
        const auto w = v->wheelPosition(i);
        if (mn[0] <= w[0] && mx[0] >= w[0] && mn[1] <= w[1] && mx[1] >= w[1] && mn[2] <= w[2] && mx[2] >= w[2])
            v->setWheelGroundHeight(i, mx[2]);
    }
}

bool RetailNpc::isOutsideSearchRadius() {
    if (requireCategory428() != 5)
        return false;
    const auto p = getPosition();
    const float dx = p[0] - searchOrigin[0], dy = p[1] - searchOrigin[1], dz = p[2] - searchOrigin[2];
    return (dx * dx + dy * dy) + dz * dz > searchRadiusSquared;
}

// ---------------------------------------------------------------- Update 0x2ffe0d
void RetailNpc::update(std::int32_t elapsed) {
    auto &owners = characterWorld();
    auto &host = npcOwners.host;
    contactRecord.accumulatedNormal = {0, 0, 0}; // +296
    auto riding = [](RetailCharacter &c) { return (c.flags240() & 0x400u) && c.getVehicle(); };

    // 0x2ffe34: lost pursuit/escort target.
    if (flags356 & 0x2000u) {
        const auto initial = target().entity();
        bool clear = !initial;
        if (!clear) {
            auto *player = owners.host.player();
            if (player && initial.get() == static_cast<RetailTargetEntity *>(player)) {
                auto *again = owners.host.player();
                if (!again)
                    throw std::runtime_error("Player disappeared between GetPlayer calls.");
                clear = !riding(*again);
            }
        }
        if (!clear) {
            const auto category = initial->levelCategory();
            if (category == 5) {
                auto *c = dynamic_cast<RetailCharacter *>(initial.get());
                if (!c)
                    throw std::logic_error("Category-5 target must be a Character.");
                clear = !riding(*c);
            } else if (category == 3) {
                clear = !host.targetVehicleHasDriver(*initial);
            }
        }
        if (clear) {
            flags356 &= ~0x2000u;
            owners.host.raiseNpcEvent(13, *this);
        }
    }
    // 0x2ffe80
    if (owners.host.inCinematic() && !name() && requireCategory428() != 3 && (flags356 & 0x40u)) {
        flags356 &= ~0x40u;
        owners.host.raiseNpcEvent(13, *this);
    }
    // 0x2ffe94
    if (isOutsideSearchRadius()) {
        auto *current = getWeapon(); // vt+0xd8
        if (current && current->weaponType() != 0) {
            const std::int32_t range = current->range() * 2;
            const std::int32_t cone = current->cone();
            if (!host.isTargetInRange(*this, static_cast<float>(range), static_cast<float>(cone)))
                owners.host.raiseNpcEvent(26, *this);
        }
    }
    // 0x2ffea0
    if (owners.host.inCinematic() && !(flags356 & 0x2800u))
        movementState().adjustedDestinationCm = movementState().destinationCm;
    else
        checkDestination();
    RetailCharacter::update(elapsed);
    auto *player = owners.host.player();

    if (!isDead()) {
        if (flags356 & 0x80u)
            host.detect(*this);
        auto &body = requireBody();
        body.SetAngularVelocity(0.f);                   // +0x48
        body.SetLinearVelocity(b2Vec2(0.f, 0.f));      // Stores +0x44 then +0x40.
        if (isDown() && healthField() > 0) {
            if (isOnErrand())
                runOrderWaits = true;
            updateCarPosIfUnderWheel();
            unknown448 += elapsed;
            if (isUnderCar()) {
                if (unknown448 > 999) {
                    const auto damage =
                        static_cast<std::int32_t>(static_cast<float>(getMaxHealth()) * 0.29999998211860657f);
                    auto hitBy = lastHitVehicle(); // Character+196, the Vehicle's LevelObject base.
                    applyDamage(damage, hitBy ? &hitBy->levelObject() : nullptr, true);
                    unknown448 = 0;
                }
            } else if (!isCurrentAnimation(164)) {
                lastHit.reset();
                lastHitKnown = false;
                if (unknown448 > 2999) {
                    setAnimation(164, 1.f, false, false, false);
                    unknown448 = 0;
                }
            }
        }
    } else {
        auto *physics = characterPhysics();
        if (physics && physics->actor().body() && isCurrentAnimation(-1))
            physics->actor().destroyBody();
        if (flags356 & 0x100000u) {
            tagForKill(false);
            host.taggedKilled();
        }
        // OG-716, a recorded deviation (AI.md): NPC::die 0x2ff01c leaves this bit alone, and an order to a dead man is lost, so a
        // script that waits for the end of his walk (opcode 5, the bit's only reader) would wait for good.
        flags356 |= 0x4000u;
    }
    // 0x2fff0c
    if (!isCurrentAnimation(-1) && hasAnimationBinding()) {
        if (host.updateAnimation(*this, static_cast<float>(elapsed)))
            switchAnim();
        if (!(flags() & 2u))
            return;
    }
    // 0x2fff34
    if (!name() && isDead() && isDown()) {
        cleanTimer += elapsed;
        std::int32_t alpha = static_cast<std::int32_t>(static_cast<float>(cleanTimer) / 3000.f * -255.f + 255.f);
        if (alpha < 0) alpha = 0;
        if (alpha > 255) alpha = 255;
        if (alpha < 255) {
            if (!sceneNode())
                throw std::runtime_error("NPC fade requires its scene (original NULL deref).");
            host.setMaterialType(*sceneNode(), 25);
            host.setAlpha(*sceneNode(), static_cast<std::uint8_t>(alpha), 0);
            if (alpha == 0) {
                host.forceDespawn(*this);
                return;
            }
        }
    }
    // 0x2fff40
    if (isDown()) {
        updateSceneNode();
        if (lastHitVehicle())
            unknown448 = 0;
        return;
    }
    auto &physics = *characterPhysics(); // Character::update already required it.
    if (std::int32_t(physics.selectedBuffer()) == npcOwners.globals.materialTypes->cliff()) {
        auto &body = requireBody();
        const auto &normal = physics.actor().heightController().state(0).normal; // PhysicInfo+48
        const auto velocity = body.GetLinearVelocity();
        const float y = normal[1] * 5.f + velocity.y;
        const float x = normal[0] * 5.f + velocity.x;
        body.SetLinearVelocity(b2Vec2(x, y));
    }
    float x, y;
    {
        const auto position = getPosition();
        y = position[1];
        x = position[0];
    }
    shadowBaseHeight = physics.actor().heightController().height(getPosition(), 0, false); // GetHeight0x31ff49
    if (!sceneNode())
        throw std::runtime_error("NPC::Update requires its scene (original NULL deref).");
    sceneNode()->root().setPosition({x, y, shadowBaseHeight + movementState().animation.rootHeight});
    sceneNode()->root().updateAbsolutePosition(false);
    if (!isDead()) {
        // 0x300060: the vehicle to avoid / pursue (+320).
        if (auto a = avoidVehicle(); a && a->isEnabled()) {
            if (a->explosionFlag() || a->explosionFinished()) {
                flags356 |= 2u;
            } else if (!(movementState().movementFlags & 0x10000u) && !(flags356 & 0x800u)) {
                const auto p = getPosition();
                const auto q = a->getPosition();
                const float dx = p[0] - q[0], dy = p[1] - q[1], dz = p[2] - q[2];
                const float distance = (dx * dx + dy * dy) + dz * dz;
                bool go = distance >= 2250000.f;
                if (!go) {
                    if (auto t = target().entity())
                        go = host.targetSpeed(*t) > 30.f;
                }
                if (go)
                    goToVehicle(a, true, true, true, false);
            }
        }
        // 0x300144: follow target (+264).
        if (auto follow = followTarget()) {
            const bool isPlayerFollow = player && follow.get() == static_cast<RetailLevelObject *>(player);
            const auto category = isPlayerFollow ? 0 : follow->levelCategory();
            if (isPlayerFollow || category == 1 || category == 5) {
                auto *leader = dynamic_cast<RetailCharacter *>(follow.get());
                if (!leader)
                    throw std::logic_error("Follow target must be a Character.");
                const auto leaderTarget = leader->target().entity();
                if ((leader->flags240() & 0x10000000u) && leaderTarget != target().entity()) {
                    host.attackTarget(*this, leaderTarget);
                } else {
                    setTarget(nullptr); // vt+0xdc
                    if (player && follow.get() == static_cast<RetailLevelObject *>(player)) {
                        if (auto primary = player->getVehicle()) { // PlayerTest primary vt+0x1c
                            if ((player->flags240() & 0x400u) && player->getVehicle())
                                goToVehicle(npcVehicle(player->getVehicle()), false, true, true, false);
                        } else if (getVehicle() && !(flags() & 2u)) {
                            host.getOutOfVehicle(*this, true, false);
                        }
                    }
                }
            }
        }
        // 0x300178
        {
            VehicleApproach approach(*this);
            retailNpcReapproachVehicle(approach);
        }
        // 0x300206
        if (!(flags356 & 0x400u)) {
            // OG-743, OG-716: he is on his feet again. The order that waited counts only if he got up by himself (clip 164,
            // then the idle clip) and nothing else keeps him busy: a script's animation takes its place.
            const bool isUp = runOrderWaits && !isCurrentAnimation(164);
            const bool runsNow = isUp && isCurrentAnimation(getSpecificAnimation(165));
            if (isUp)
                runOrderWaits = false;
            if ((flags356 & 0x840u) == 0x40u && !(movementState().movementFlags & 0x30000u) &&
                !(flags356 & 0x2000u)) {
                if (!attackState452 && !isDown()) {
                    if (!unknown412)
                        throw std::logic_error("NPC +412 read before Load wrote it.");
                    host.triggerCombatSFX(*unknown412);
                }
                host.attackCurrentTarget(*this);
            } else if ((flags356 & 1u) || (flags356 & 2u)) {
                if (runsNow && isOnErrand()) {
                    if (flags356 & 1u)
                        characterWalkToLocation(movementState().destinationCm);
                    else
                        characterRunToLocation(movementState().destinationCm);
                }
                const auto adjusted = movementState().adjustedDestinationCm; // stack copy
                turnToward(adjusted);
                movementState().animation.rootMotion = true; // Character+149
                const auto &d = movementState().destinationCm;
                const float dx = d[0] - x, dy = d[1] - y;
                if (dx * dx + dy * dy < static_cast<float>(movementState().destinationLimitSquared)) {
                    flags356 &= ~3u;
                    if (!(flags356 & 0x400000u))
                        stop(); // vt+0x70
                    VehicleApproach approach(*this);
                    if (!retailNpcArriveAtVehicle(approach)) {
                        flags356 |= 0x4000u;
                        owners.host.raiseNpcEvent(1, *this);
                        startTurn(8.f);
                    }
                }
            } else if (flags356 & 8u) {
                auto &body = requireBody();
                body.SetLinearVelocity(b2Vec2(0.f, 0.f));
                waitElapsed += elapsed;
                if (waitElapsed / 1000 > waitDuration) {
                    owners.host.raiseNpcEvent(5, *this);
                    flags356 &= ~8u;
                }
            } else if (flags356 & 16u) {
                auto &body = requireBody();
                body.SetLinearVelocity(b2Vec2(0.f, 0.f));
            }
        }
        // 0x30029a
        if ((flags356 & 4u) && isCurrentAnimation(getSpecificAnimation(165))) {
            flags356 |= 0x8000u;
            goToNextPoint(false);
        }
    }
    updateSceneNode();
}

// ===========================================================================
// NPC combat (OG-143). See retail_npc.h and COMBAT.md.
// ===========================================================================
namespace {
using NCtx = RetailNpcCombatContext;
using NPoint = RetailCombatPoint;
float npcDistance(const NPoint &a, const NPoint &b) {
    // vector3d::getDistanceFrom: (a - b).getLength() (sqrtf of the float sum).
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return std::sqrt(x * x + y * y + z * z);
}
RetailCombatWeapon &npcWeapon(NCtx c) {
    RetailCombatWeapon *w = c.npc.npcWeaponField();
    if (!w)
        throw RetailCombatError("NPC weapon (+308) is NULL (original NULL dereference).");
    return *w;
}
RetailCombatObject npcRequireTarget(NCtx c) {
    RetailCombatObject t = c.npc.combatTarget();
    if (!t)
        throw RetailCombatError("NPC target is NULL (original NULL dereference).");
    return t;
}
bool targetIsCharacterKind(NCtx c, RetailCombatObject t) {
    const std::int32_t k = c.host.objectCategory(t);
    return k == 5 || k == 8;
}
std::uint32_t deadlineOf(RetailNpcCombat &self) {
    // static_cast<unsigned>(unknown340 + unknown344): wrapping signed32 sum.
    return static_cast<std::uint32_t>(self.npcAttackTime()) + static_cast<std::uint32_t>(self.npcAttackDelay());
}
} // namespace

void retailNpcAttachWeaponToHand(NCtx c, void *hand, void *model) {
    if (!hand)
        return;
    c.host.handRemoveAll(hand);
    if (model) {
        c.host.handAddChild(hand, model);
        c.host.setNodeVisible(hand, true);
        c.host.setNodeVisible(model, true);
    }
}

void retailNpcEquipWeapon(NCtx c, bool forceUnarmed, bool swapHands) {
    c.npc.npcRemoveAndDestroyWeapon();
    if (forceUnarmed || (!c.npc.combatIsDead() && (c.npc.npcFlags356() & 0x40000u)))
        c.npc.npcCreateWeapon(0);
    else
        c.npc.npcCreateWeapon(c.npc.npcWeaponType());
    void *leftModel = nullptr, *rightModel = nullptr;
    if (npcWeapon(c).weaponType() != 0) {
        if (swapHands) {
            leftModel = npcWeapon(c).sceneNode();
            if (npcWeapon(c).isDouble())
                rightModel = npcWeapon(c).secondaryNode();
        } else {
            rightModel = npcWeapon(c).sceneNode();
            if (npcWeapon(c).isDouble())
                leftModel = npcWeapon(c).secondaryNode();
        }
    }
    retailNpcAttachWeaponToHand(c, c.npc.npcLeftHand(), leftModel);
    retailNpcAttachWeaponToHand(c, c.npc.npcRightHand(), rightModel);
}

void retailNpcAcquireTarget(NCtx c) {
    if (!c.npc.combatTarget())
        c.npc.npcStoreTarget(c.host.attackableTarget(c.npc.combatSelf()));
}

void retailNpcArrest(NCtx c) {
    if (c.host.playerUnknown417()) {
        c.host.setPlayerUnknown424(false);
    } else {
        c.host.playerClearTarget();
        c.host.setPlayerUnknown424(true);
    }
}

void retailNpcFreeze(NCtx c) {
    if (c.npc.combatIsDead())
        return;
    std::uint32_t &flags = c.npc.npcFlags356();
    flags = (flags & ~15u) | 0x10u;
    if (RetailCombatObject by = c.npc.npcTargetingCharacter())
        c.npc.npcTurnToward(c.host.objectPosition(by));
    c.npc.combatSetAnimation(37, 1.f, false, false, false);
    std::int32_t sound;
    switch (c.host.combatRand48() % 2) {
    case 0: sound = c.npc.npcDriverBehavior() ? 88 : 86; break;
    case 1: sound = c.npc.npcDriverBehavior() ? 76 : 73; break;
    default: return;
    }
    c.host.combatPlaySound(sound);
}

void retailNpcFlee(NCtx c, const NPoint &point) {
    if (c.npc.combatIsDead())
        return;
    std::uint32_t &flags = c.npc.npcFlags356();
    flags &= ~0x1cu;
    flags |= 0x400004u;
    c.npc.npcSetDestination(point, 100);
    c.npc.npcCharacterRunToLocation(point);
    if (c.npc.combatAnimation() == 34)
        c.npc.combatSetAnimation(35, 1.f, false, false, false);
    if (!(c.npc.npcFlags356() & 2u))
        c.host.combatPlaySound(c.npc.npcDriverBehavior() ? 91 : 65);
    c.npc.npcFlags356() |= 2u;
}

void retailNpcFleeDefault(NCtx c) {
    if (RetailCombatObject by = c.npc.npcTargetingCharacter()) {
        retailNpcFlee(c, c.host.objectPosition(by));
    } else {
        const NPoint front = c.npc.combatFront();
        retailNpcFlee(c, {-front[0], -front[1], -front[2]});
    }
}

void retailNpcDie(NCtx c, bool flag) {
    c.npc.npcCharacterDie(flag);
    c.host.raiseNpcDeath(c.npc.combatSelf());
    if (c.npc.npcFlags356() & 0x200u) {
        c.host.raiseNpcEvent(19, c.npc.combatSelf()); // EvNPC::DeathFlag512
        c.npc.npcFlags356() &= ~0x200u;
    }
    c.host.raiseNpcEvent(14, c.npc.combatSelf()); // EvNPC::Death
    c.npc.npcFlags356() &= ~0x2dfu;
    retailNpcEquipWeapon(c, false, false);
    NPoint position = c.npc.combatPosition();
    if (npcWeapon(c).flags4() & 8u) { // Weapon::dropsOnNPCDeath
        c.host.dropItem(npcWeapon(c).metatype(), position, 0);
        position[1] += 50.0f;
        c.npc.npcRemoveAndDestroyWeapon();
    }
    if (c.npc.npcCashDrop() > 0)
        c.host.dropItem(16, position, c.npc.npcCashDrop());
}

bool retailNpcAttackCurrentTarget(NCtx c) {
    const RetailCharacterCombatContext cc = c.characterContext();
    RetailNpcCombat &self = c.npc;
    std::uint32_t &movement = self.combatFlags240();
    if (!self.combatTarget()) {
        retailNpcAcquireTarget(c);
        if (!self.combatTarget()) {
            self.combatGoToIdle();
            c.host.raiseNpcEvent(13, self.combatSelf());
            self.npcFlags356() &= ~0x40u;
            return false;
        }
    }
    {
        RetailCombatObject current = self.combatTarget();
        if (self.combatFaction() == 2 && c.host.objectCategory(current) != 8 && c.host.objectHealth(current) <= 25) {
            self.npcStoreTarget(nullptr);
            c.host.raiseNpcEvent(12, self.combatSelf());
            return false;
        }
    }
    if (c.host.objectIsDead(npcRequireTarget(c))) {
        self.npcStoreTarget(nullptr);
        return false;
    }
    if (targetIsCharacterKind(c, self.combatTarget()) && c.host.objectAnimation(self.combatTarget()) == 164)
        return false;
    if (self.combatAnimation() == 164 || self.combatAnimation() == 86 || self.combatAnimation() == 175)
        return false;
    if (movement & 0x100000u)
        return false;
    if (c.host.objectCategory(self.combatTarget()) == 3 && npcWeapon(c).weaponType() == 0) {
        self.npcGoToVehicle(self.combatTarget(), true, true, false, true);
        return false;
    }
    {
        RetailCombatObject t = self.combatTarget();
        if (targetIsCharacterKind(c, t) && (c.host.objectMovementFlags(t) & 0x400u) && c.host.objectVehicle(t)) {
            if (npcWeapon(c).weaponType() == 0) {
                self.npcGoToVehicle(c.host.objectVehicle(self.combatTarget()), true, true, false, true);
                return false;
            }
            self.npcSetRememberedTarget(self.combatTarget());
            self.npcSetTarget(c.host.objectVehicle(self.combatTarget()));
        } else if (c.host.objectCategory(t) == 3 && !c.host.vehicleDriver(t)) {
            if (RetailCombatObject remembered = self.npcRememberedTarget()) {
                self.npcSetTarget(remembered);
                self.npcSetRememberedTarget(nullptr);
            } else {
                c.host.raiseNpcEvent(13, self.combatSelf());
            }
        }
    }
    const NPoint position = self.combatPosition();
    const NPoint targetPosition = c.host.objectPosition(npcRequireTarget(c));
    const float distance = npcDistance(position, targetPosition);
    if (npcWeapon(c).weaponType() == 0 && self.npcWeaponType() != 0 &&
        distance > static_cast<float>(c.host.unarmedRange()) && !(self.npcFlags356() & 0x80u)) {
        retailNpcEquipWeapon(c, false, false);
        retailCharacterGoToCombatIdle(cc);
    }
    std::int32_t &accuracy = self.combatAccuracy();
    if (npcWeapon(c).weaponType() == 8) {
        retailCharacterTurnTowardTarget(cc, self.npcTurnStep());
        const std::uint32_t now = c.host.combatRealTime();
        if (!retailCharacterIsFacingTarget(cc, npcRequireTarget(c)))
            return false;
        if (!(now > deadlineOf(self)))
            return false;
        self.npcTurnStep() = 5.0f;
        if (distance >= static_cast<float>(npcWeapon(c).range() * 40) &&
            distance <= static_cast<float>(npcWeapon(c).range() * 60))
            accuracy = 20;
        else if (distance > static_cast<float>(npcWeapon(c).range() * 40))
            accuracy = 13;
        else if (distance < static_cast<float>(npcWeapon(c).range() * 60))
            accuracy = 25;
        else
            accuracy = 0;
        bool attacked = !(self.npcFlags356() & 0x800000u);
        if (attacked)
            attacked = retailCharacterAttack(cc);
        self.npcAttackTime() = static_cast<std::int32_t>(now);
        self.npcAttackDelay() = c.host.combatRand48() % 1000 + 1500;
        return attacked;
    }
    if (distance > static_cast<float>(npcWeapon(c).range())) {
        if (!self.npcIsOutsideSearchRadius())
            retailCharacterRunToTarget(cc, 0);
        self.npcRun436() = true;
        accuracy = 0;
        return false;
    }
    if (npcWeapon(c).weaponType() != 0 && distance <= static_cast<float>(c.host.unarmedRange())) {
        retailNpcEquipWeapon(c, true, false);
        retailCharacterGoToCombatIdle(cc);
    }
    npcWeapon(c).weaponType(); // the value is unused
    if (npcWeapon(c).weaponType() == 0) {
        self.npcAttackCount() = 0;
        self.npcAttackLimit() = 0;
        accuracy = 16;
    } else if (distance >= static_cast<float>(npcWeapon(c).range()) * 0.4f &&
               distance <= static_cast<float>(npcWeapon(c).range()) * 0.6f) {
        self.npcAttackCount() = 0;
        self.npcAttackLimit() = c.host.combatRand48() % 5;
        accuracy = npcWeapon(c).weaponType() != 8 ? 16 : 20;
    }
    bool attacked = false;
    if (self.npcFlags356() & 0x800000u) {
        self.npcAttackCount() = 0;
        self.npcAttackLimit() = 1;
        attacked = true;
    }
    if (self.npcAttackCount() <= self.npcAttackLimit()) {
        if (!(movement & 0x4000000u) || self.combatAnimation() == self.combatSpecificAnimation(188) ||
            self.combatAnimation() == self.combatSpecificAnimation(202)) {
            retailCharacterGoToCombatIdle(cc);
            return attacked;
        }
        retailCharacterTurnTowardTarget(cc, self.npcTurnStep());
        const std::uint32_t now = c.host.combatRealTime();
        if (!retailCharacterIsFacingTarget(cc, npcRequireTarget(c)))
            return attacked;
        if (now > deadlineOf(self)) {
            self.npcTurnStep() = 5.0f;
            if (!(self.npcFlags356() & 0x800000u))
                attacked = retailCharacterAttack(cc);
            self.npcAttackTime() = static_cast<std::int32_t>(now);
            ++self.npcAttackCount();
            if (npcWeapon(c).weaponType() == 0) {
                const std::int32_t span = self.npcDelayMaximum() - self.npcDelayMinimum();
                if (span == 0)
                    throw RetailCombatError("NPC attack delay span is zero (original integer division by zero).");
                self.npcAttackDelay() = c.host.combatRand48() % span + self.npcDelayMinimum();
            } else {
                self.npcAttackDelay() = c.host.combatRand48() % 1000 + 1500;
            }
        }
        return attacked;
    }
    if ((movement & 0x10000000u) && !(movement & 0x20000000u))
        return attacked;
    if (distance > static_cast<float>(npcWeapon(c).range()) * 0.4f) {
        if (!self.npcIsOutsideSearchRadius())
            retailCharacterRunToTarget(cc, 0);
        accuracy = npcWeapon(c).weaponType() == 8 ? 13 : 0;
        if (c.host.combatRand48() % 1000 > 990) {
            self.npcAttackCount() = 0;
            self.npcAttackLimit() = 1;
        }
        return attacked;
    }
    if (distance < static_cast<float>(npcWeapon(c).range()) * 0.6f) {
        if (!self.npcIsOutsideSearchRadius()) {
            npcWeapon(c).weaponType();
            retailCharacterRunToTarget(cc, static_cast<std::int32_t>(static_cast<float>(npcWeapon(c).range()) * 0.5f));
        }
        self.npcTurnStep() = 10.0f;
        if (c.host.combatRand48() % 1000 > 990) {
            self.npcAttackCount() = 0;
            self.npcAttackLimit() = 1;
        }
        accuracy = npcWeapon(c).weaponType() == 8 ? 25 : 100;
        return attacked;
    }
    return attacked;
}

// ---- RetailNpcCombatBinding: the canonical RetailNpc as its combat code reaches it.
namespace {
template <typename T> T requireWord(const std::optional<T> &v, const char *what) {
    if (!v)
        throw RetailCombatError(std::string("NPC ") + what + " was never written (the ctor leaves it unset).");
    return *v;
}
std::shared_ptr<RetailTargetEntity> asEntity(RetailCombatObject o) {
    return o ? std::static_pointer_cast<RetailTargetEntity>(o->shared_from_this()) : nullptr;
}
} // namespace

RetailNpcCombatBinding::RetailNpcCombatBinding(RetailNpc &n, RetailNpcHost &h, RetailNpcCombatBindingHost &b,
                                               RetailNpcCombatHost &w, RetailCharacterGlobals &cg,
                                               RetailCharacterCombatGlobals &g)
    : npc(n), npcHost(h), bindings(b), world(w), characterGlobals(cg), combatGlobals(g) {}

std::uint32_t &RetailNpcCombatBinding::combatFlags240() { return npc.movementState().movementFlags; }
std::int32_t RetailNpcCombatBinding::combatAnimation() { return npc.currentAnimationId(); }
std::int32_t &RetailNpcCombatBinding::combatNextAnimation() { return npc.nextAnimationWord(); }
std::int32_t &RetailNpcCombatBinding::combatPunchIndex() { return npc.punchIndexWord(); }
std::int32_t &RetailNpcCombatBinding::combatPunchLast() { return npc.punchLastWord(); }
std::int32_t &RetailNpcCombatBinding::combatKickIndex() { return npc.kickIndexWord(); }
std::int32_t &RetailNpcCombatBinding::combatAccuracy() { return npc.accuracyWord(); }
float RetailNpcCombatBinding::combatHeight156() { return npc.height156Value(); }
RetailCombatObject RetailNpcCombatBinding::combatSelf() { return &npc; }
RetailCombatObject RetailNpcCombatBinding::combatTarget() {
    const auto entity = npc.target().entity();
    if (!entity)
        return nullptr;
    auto *object = dynamic_cast<RetailLevelObject *>(entity.get());
    if (!object)
        throw RetailCombatError("NPC target is not a LevelObject.");
    return object;
}
std::int32_t RetailNpcCombatBinding::combatCategory() { return npc.levelCategory(); }
std::int32_t RetailNpcCombatBinding::combatCategory428() { return npc.npcCategory428(); }
std::int32_t RetailNpcCombatBinding::combatFaction() { return requireWord(npc.faction424(), "faction (+424)"); }
std::uint32_t RetailNpcCombatBinding::combatFlags356() { return npc.flags356Value(); }
bool RetailNpcCombatBinding::combatSetAnimation(std::int32_t id, float speed, bool loop, bool root, bool dir) {
    return npc.setAnimation(id, speed, loop, root, dir);
}
bool RetailNpcCombatBinding::combatShoot(float speed, bool pressed) {
    return retailCharacterShoot(context().characterContext(), speed, pressed); // NPC vt+0xa4 = Character::shoot
}
RetailCombatWeapon *RetailNpcCombatBinding::combatWeaponOrNull() {
    RetailWeapon *w = npc.getWeapon();
    return w ? &bindings.combatWeapon(*w) : nullptr;
}
RetailCombatPoint RetailNpcCombatBinding::combatPosition() { return npc.getPosition(); }
RetailCombatPoint RetailNpcCombatBinding::combatFront() { return npc.getFront(); }
RetailCombatPoint RetailNpcCombatBinding::combatRight() { return npc.getRight(); }
RetailActorHeadingQuaternion RetailNpcCombatBinding::combatRotation() {
    if (!npc.sceneNode())
        throw RetailCombatError("turnTowardTarget without a scene node (original NULL dereference).");
    return npc.sceneNode()->root().rotation();
}
void RetailNpcCombatBinding::combatSetRotation(const RetailActorHeadingQuaternion &q) {
    if (!npc.sceneNode())
        throw RetailCombatError("turnTowardTarget without a scene node (original NULL dereference).");
    npc.sceneNode()->root().setRotation(q);
}
std::int32_t RetailNpcCombatBinding::combatSpecificAnimation(std::int32_t id) { return npc.getSpecificAnimation(id); }
bool RetailNpcCombatBinding::combatIsPlayer() { return npc.isPlayer(); }
bool RetailNpcCombatBinding::combatIsDead() { return npc.isDead(); }
void RetailNpcCombatBinding::combatGoToIdle() { npc.goToIdle(); }
void RetailNpcCombatBinding::combatRunToLocation(const RetailCombatPoint &p) { npc.runToLocation(p); }
void RetailNpcCombatBinding::combatRemoveCollisions() { npc.removeCollisions(); }
void RetailNpcCombatBinding::combatResetCollisions() { npc.resetCollisions(); }
void RetailNpcCombatBinding::combatHide() { npc.hide(); }
void RetailNpcCombatBinding::combatSetNpcHitByCar(bool v) { npc.setNpcHitByCar(v); }
void RetailNpcCombatBinding::combatShadowSetVisible(bool v) {
    if (!npc.shadowNode())
        throw RetailCombatError("Character shadow node is NULL (original NULL dereference).");
    npc.shadowNode()->setVisible(v);
}
void RetailNpcCombatBinding::combatHijacked() { bindings.hijacked(npc); }
void RetailNpcCombatBinding::combatPositionInVehicle(bool v) { bindings.positionInVehicle(npc, v); }
void RetailNpcCombatBinding::combatExitVehicle(bool v) { bindings.exitVehicle(npc, v); }
void RetailNpcCombatBinding::combatGetInVehicle(bool v) { bindings.getInVehicle(npc, v); }
void RetailNpcCombatBinding::combatCloseVehicleDoorFromInside(bool v) { bindings.closeVehicleDoorFromInside(npc, v); }
void RetailNpcCombatBinding::combatThrowOutDriver(bool v) { bindings.throwOutDriver(npc, v); }
RetailCombatSeatVehicle &RetailNpcCombatBinding::combatVehicle() { return bindings.seatVehicle(npc); }
std::uint32_t &RetailNpcCombatBinding::npcFlags356() { return npc.flags356Word(); }
RetailCombatWeapon *RetailNpcCombatBinding::npcWeaponField() { return combatWeaponOrNull(); }
void RetailNpcCombatBinding::npcRemoveAndDestroyWeapon() {
    // GameObjectManager::RemoveAndDestroy0x315f05 returns at once for NULL.
    if (RetailWeapon *w = npc.getWeapon())
        npcHost.removeAndDestroy(*w);
    npc.setWeaponObject(nullptr);
}
void RetailNpcCombatBinding::npcCreateWeapon(std::int32_t type) { npc.setWeaponObject(npcHost.createWeapon(type)); }
std::int32_t RetailNpcCombatBinding::npcWeaponType() { return requireWord(npc.weaponTypeValue(), "weaponType (+392)"); }
void *RetailNpcCombatBinding::npcLeftHand() { return const_cast<void *>(npc.leftHandNode()); }
void *RetailNpcCombatBinding::npcRightHand() { return const_cast<void *>(npc.rightHandNode()); }
RetailCombatObject RetailNpcCombatBinding::npcRememberedTarget() { return npc.rememberedTargetValue(); }
void RetailNpcCombatBinding::npcSetRememberedTarget(RetailCombatObject o) { npc.setRememberedTarget(o); }
RetailCombatObject RetailNpcCombatBinding::npcTargetingCharacter() { return npc.targetingCharacterValue(); }
std::int32_t &RetailNpcCombatBinding::npcAttackTime() { return npc.attackTimeWord(); }
std::int32_t &RetailNpcCombatBinding::npcAttackDelay() { return npc.attackDelayWord(); }
std::int32_t &RetailNpcCombatBinding::npcAttackCount() { return npc.attackCountWord(); }
std::int32_t &RetailNpcCombatBinding::npcAttackLimit() { return npc.attackLimitWord(); }
std::int32_t RetailNpcCombatBinding::npcDelayMinimum() { return requireWord(npc.loadedWords().unknown404, "+404"); }
std::int32_t RetailNpcCombatBinding::npcDelayMaximum() { return requireWord(npc.loadedWords().unknown408, "+408"); }
float &RetailNpcCombatBinding::npcTurnStep() { return npc.attackTurnStepWord(); }
bool &RetailNpcCombatBinding::npcRun436() { return npc.attackRunWord(); }
std::int32_t RetailNpcCombatBinding::npcCashDrop() { return requireWord(npc.cash416(), "cash (+416)"); }
std::int32_t RetailNpcCombatBinding::npcDriverBehavior() { return requireWord(npc.driverBehaviorValue(), "driverBehavior (+240)"); }
void RetailNpcCombatBinding::npcStoreTarget(RetailCombatObject o) { npc.RetailCharacter::setTarget(asEntity(o)); }
void RetailNpcCombatBinding::npcSetTarget(RetailCombatObject o) { npc.setTarget(asEntity(o)); }
void RetailNpcCombatBinding::npcGoToVehicle(RetailCombatObject v, bool a, bool b, bool c, bool d) {
    npc.goToVehicle(bindings.combatVehicleOf(v), a, b, c, d);
}
bool RetailNpcCombatBinding::npcIsOutsideSearchRadius() { return npc.isOutsideSearchRadius(); }
void RetailNpcCombatBinding::npcCharacterDie(bool v) { npc.RetailCharacter::die(v); }
void RetailNpcCombatBinding::npcSetDestination(const RetailCombatPoint &p, std::int32_t l) { npc.setDestination(p, l); }
void RetailNpcCombatBinding::npcCharacterRunToLocation(const RetailCombatPoint &p) { npc.characterRunToLocation(p); }
void RetailNpcCombatBinding::npcTurnToward(const RetailCombatPoint &p) { npc.turnToward(p); }

// ---------------------------------------------------------------- isHostileTo (OG-181)
// NPC::isHostileTo(LevelObject*) 0x2fe0e9 (0x2fe0e8..0x2fe15e), branch for branch.
bool retailNpcIsHostileTo(const RetailNpcHostility &npc, const RetailNpcHostilityTarget &target,
                          const RetailLevelObject *playerObject, const RetailFactions &factions) {
    if (!(npc.flags356 & 0x40u)) // 0x2fe0f8 lsls #25 / bpl
        return false;
    if (npc.target260 == target.object) // 0x2fe102
        return true;
    if (playerObject == target.object) // 0x2fe110: GetPlayer() (+4; NULL stays NULL)
        return factions.isFactionEnemy(requireWord(npc.faction424, "faction (+424)")); // 0x2fe14e
    if (!target.object) // 0x2fe11a ldrb [target, #0x24]
        throw RetailCombatError("NPC::isHostileTo reads the objectType of a NULL target (original NULL deref).");
    if (target.category != 5) // 0x2fe120
        return false;
    const std::int32_t mine = requireWord(npc.faction424, "faction (+424)");     // 0x2fe128
    const std::int32_t theirs = requireWord(target.faction424, "faction (+424)"); // 0x2fe12a
    if (mine == 2)
        return theirs == 1; // 0x2fe138
    if (mine == 1)
        return theirs == 2; // 0x2fe154
    return false;
}
