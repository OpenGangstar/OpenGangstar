#include "world_host_player_frame.h"

#include "filesystem.h"
#include "retail_actor_animation.h"
#include "retail_actor_heading.h"
#include "retail_actor_pose.h"
#include "retail_actor_scene.h"
#include "retail_ai.h"
#include "retail_camera.h"
#include "retail_controls.h"
#include "retail_events.h"
#include "retail_game_object_list.h"
#include "retail_npc.h"
#include "retail_player.h" // OG-625: retailPlayerOrientTurn
#include "retail_random48.h"
#include "retail_save.h"
#include "retail_scene.h"
#include "retail_vehicle.h"
#include "retail_wanted.h"
#include "world_host_npc.h"
#include "world_host_spawn.h"
#include "world_host_targets.h"

#include <stdexcept>
#include <string>

namespace {
[[noreturn]] void nullDereference(const std::string &what) {
    throw RetailPlayerNullDereference("PlayerTest NULL dereference: " + what);
}

constexpr std::int32_t evPlayer = 22;     // EvPlayer {state +8}
constexpr std::int32_t evNpcVehicle = 19; // EvNPCVehicle {type +8, Vehicle +12}
constexpr std::int32_t categoryVehicle = 3, categoryNpc = 5;
constexpr std::uint32_t rentedFlag = 0x10000u; // Vehicle flags344 bit 16 (Vehicle::rent)

// lrand48() % n as the ARM code computes it (signed remainder; lrand48 is never negative).
std::int32_t randomRemainder(RetailRandom48 &random, std::int32_t n) { return random.lrand48() % n; }
} // namespace

// ------------------------------------------------------------------ PlayerTest::orientTowards 0x302241
bool retailPlayerOrientTowards(RetailPlayerObject &player, const RetailActorHeadingPoint &direction) {
    // GetRight (vt+0x38) of the Character, then direction.normalize() 0x20a2d1 (the argument copy).
    const auto right = player.getRight();
    const auto n = retailSceneNormalizeVector(direction);
    // OG-625: the turn arithmetic is the one body retailPlayerOrientTurn (retail_player.cpp, shared with CityRender):
    // dot = (r.x * n.x + r.y * n.y) + r.z * n.z; angle = dot * (700.0f * unknown336) (0x3022a6..0x3022b0) *
    // -DEGTORAD (0xbc8efa35); aligned = dot < 0.01f && dot > -0.01f (0x302312..0x302338), the return value.
    const auto turn = retailPlayerOrientTurn({right[0], right[1], right[2]}, {n[0], n[1], n[2]}, player.unknown336);
    // sceneNode (+16) vt+0xa8 getRotation, quaternion().set(0, 0, angle) 0x2185c9, operator* 0x24eb35,
    // sceneNode vt+0xac setRotation (the node's own rotation; no LevelObject::SetRotation).
    auto *scene = player.sceneNode();
    if (!scene)
        nullDereference("PlayerTest::orientTowards 0x3022b4: sceneNode (+16) getRotation");
    auto &node = scene->root();
    const auto rotation = node.rotation();
    node.setRotation(retailActorQuaternionMultiply(rotation, retailSceneYawQuaternion(turn.angle)));
    // facing (Character +0x38) = GetFront() (vt+0x3c, the cached absolute matrix).
    const auto front = player.getFront();
    player.facing = {front[0], front[1], front[2]};
    // 0x302312..0x302338: dot < 0.01f (0x3c23d70a) && dot > -0.01f (0xbc23d70a).
    return turn.aligned;
}

// ------------------------------------------------------------------ PlayerTest::onObjectKilled 0x304c05
void retailPlayerOnObjectKilled(RetailLevelObject &target, const RetailPlayerKillOwners &o) {
    // LevelObject::s_type[byte +36] (0x304c16..0x304c1e): the table, not the vt+0x24 override.
    const std::int32_t category = target.RetailLevelObject::getSpawnType();
    std::int32_t state = 0;
    if (category == categoryNpc) {
        auto *npc = dynamic_cast<RetailCharacter *>(&target);
        if (!npc)
            throw std::logic_error("PlayerTest::onObjectKilled: an s_type 5 object that is not a Character (NPC +428).");
        state = retailPlayerOnKilledNpc(npc->npcCategory428(), target.flags(),
                                        [&](std::int32_t sound) { o.sound.playSound(sound, false); }, o.random);
    } else if (category == categoryVehicle) {
        // 0x304c32: flags4 bit 0x80, then Vehicle +240 == 3.
        if (target.flags() & 0x80u) {
            auto *vehicle = dynamic_cast<RetailVehicle *>(&target);
            if (!vehicle)
                throw std::logic_error("PlayerTest::onObjectKilled: an s_type 3 object that is not a Vehicle (+240).");
            state = vehicle->kind240() == 3 ? 7 : 0;
        } else {
            state = 1;
        }
    } else {
        return; // 0x304c28
    }
    // Application::GetInstance() +0x38 ->raise(EvPlayer(22) {+8 state}); the stack event's destructor.
    o.events.raise(RetailAiEvent(evPlayer, state, nullptr));
}

// OG-442: the NPC branch (s_type 5) of PlayerTest::onObjectKilled 0x304c05 over the NPC's words.
std::int32_t retailPlayerOnKilledNpc(std::int32_t kind, std::uint32_t flags4,
                                     const std::function<void(std::int32_t)> &playSound, RetailRandom48 &random) {
    std::int32_t state = 0;
    {
        // NPC +428 (0x304c64): `kind`.
        std::int32_t sound = -1;
        switch (kind) {
        case 0: // 0x304d08
            if (randomRemainder(random, 2) == 1)
                sound = 93;
            break;
        case 1: // 0x304d8a
        case 2: // 0x304dc8
            switch (randomRemainder(random, 3)) {
            case 1: sound = 83; break;
            case 2: sound = 71; break;
            default: break;
            }
            break;
        case 3: // 0x304e08
            if (randomRemainder(random, 2) == 1)
                sound = 77;
            break;
        default:
            break;
        }
        // SoundManager::getInstance(); +140 = 1; playEx(sound, NULL, false, 1.0f, 0, true, 1.0f, NULL); +140 = 0.
        if (sound >= 0)
            playSound(sound);
        // 0x304c80: flags4 bit 0x80, then NPC +428 (re-read) == 3.
        if (flags4 & 0x80u)
            state = kind == 3 ? 7 : 0;
        else
            state = 1;
    }
    return state;
}

// ------------------------------------------------------------------ RetailWorldPlayerFrame
RetailPlayerObject &RetailWorldPlayerFrame::player(const char *callee) {
    if (auto *p = o.player ? o.player() : nullptr)
        return *p;
    throw std::logic_error(std::string(callee) + " before GS3DStuff::load step 9 built the Player (PlayerTest::"
                                                 "GetPlayer is NULL).");
}

// OG-255: the Vehicle* a Player object word holds (RetailPlayerObjectWords::require on the Player: the
// empty word is the original NULL dereference; a word of a dead object throws). An object that is not a
// RetailVehicle throws (the original word is a Vehicle*).
RetailVehicle &RetailWorldPlayerFrame::vehicle(RetailPlayerObjectWord word, const char *callee) {
    auto &object = player(callee).objectWords().require(word, callee);
    auto *found = dynamic_cast<RetailVehicle *>(&object);
    if (!found)
        throw std::logic_error(std::string(callee) + ": the Player's object word " + std::to_string(word.id()) +
                               " holds a LevelObject that is not a RetailVehicle (the original word is a Vehicle*).");
    return *found;
}

// PlayerTest::Update 0x305022..0x30502e: WantedLevelManager::getInstance(); +8 = 0; _processWantedLevel().
void RetailWorldPlayerFrame::processWantedLevel() {
    o.wanted().level = 0;
    o.processWantedLevel();
}

// PlayerTest::Update 0x304fc2: CControlManager::update 0x32d72d on Application +0x48.
void RetailWorldPlayerFrame::controlsUpdate() { o.controls().update(); }

// CameraManager::getInstance()->getPosition() 0x331ff1 (PlayerTest::move 0x3057c8).
RetailActorHeadingPoint RetailWorldPlayerFrame::cameraPosition() {
    const auto &p = o.camera.position();
    return {p[0], p[1], p[2]};
}

// Character::updateAnimation 0x2f3489 on the Player (PlayerTest::updateAnim 0x303fe9 calls it when the
// current animation is not -1 and the AnimationInfo is bound). OG-625: the one body, retailCharacterUpdateAnimation
// (retail_character.h), through world_host_npc.h's RetailCharacterBoundAnimation overload.
bool RetailWorldPlayerFrame::updateAnimation(float elapsed) {
    auto &p = player("Character::updateAnimation 0x2f3489");
    const auto *bound = p.animationBinding();
    // 0x2f349a: a NULL AnimationInfo root (+168) returns true before reading +164.
    if (!bound || !bound->rootInstance())
        return true;
    auto pose = o.pose ? o.pose(*bound) : nullptr; // the animator +164 holds (0x2f34e2)
    if (!pose)
        throw std::logic_error("Character::updateAnimation 0x2f3489: the Player's AnimationInfo has no animator (the "
                               "K04 context scene that bound it built none).");
    auto *physics = p.characterPhysics();
    auto *body = physics ? physics->actor().body() : nullptr;
    auto &binding = const_cast<RetailActorAnimationBinding &>(*bound); // the Player's live AnimationInfo
    const bool last = retailCharacterUpdateAnimation(p, binding, elapsed, pose.get(), body);
    if (physics)
        physics->actor().ownerState().rootZCm = p.movementState().animation.rootHeight; // +156 owner read
    return last;
}

// PlayerTest::setAnim 0x3018d1: ISceneNode::getPosition 0x272a2d (RelativeTranslation) of the
// AnimationInfo root node (+168).
RetailActorHeadingPoint RetailWorldPlayerFrame::rootBonePosition() {
    auto &p = player("ISceneNode::getPosition 0x272a2d (AnimationInfo +168)");
    const auto *bound = p.animationBinding();
    const auto *root = bound ? static_cast<const RetailActorSceneNode *>(bound->rootInstance()) : nullptr;
    if (!root)
        nullDereference("PlayerTest::setAnim: AnimationInfo root (+168) getPosition");
    return root->position();
}

// PlayerTest::Update 0x3052f4..0x30532a: EventManager::raise(EvNPCVehicle(19) {+8 id, +12 PlayerTest +312}).
void RetailWorldPlayerFrame::raiseNpcVehicleEvent(std::int32_t id, RetailPlayerObjectWord word) {
    RetailLevelObject *subject = word ? &vehicle(word, "EventManager::raise(EvNPCVehicle) 0x35494d") : nullptr;
    o.events().raise(RetailAiEvent(evNpcVehicle, id, subject));
}

bool RetailWorldPlayerFrame::vehicleIsDead(RetailPlayerObjectWord word) {
    return vehicle(word, "Vehicle::isDead 0x307b71 (vt+0x54)").isDead();
}

// PlayerTest::moveTo(Vehicle const&) 0x302361 (OG-603): the one body, RetailPlayer::moveTo over the Player
// (RetailPlayerObject::moveToVehicle: GetPosition, the NULL Vehicle& check, the door choice, the +324 store,
// setAnim / orientTowards / the destination / facing, initDriving(true) without a clear door), with this
// part's three door reads below bound for its duration.
bool RetailWorldPlayerFrame::moveTo(RetailPlayerObjectWord word) {
    return player("PlayerTest::moveTo 0x302361").moveToVehicle(word, *this);
}

namespace {
// The Vehicle's door dummy: +316 (left) or +320 (right). PlayerTest::moveTo reads both words (0x302390 /
// 0x30239c), then calls vt+0xb8 of +316 (0x3023a6 `ldr r3, [r2]`) and of +320 (0x3023b6 `ldr r3, [r4]`); a
// later read of the chosen +324 (0x3024b0 vt+0xb8, 0x302534 vt+0x38) is one of those two nodes.
const RetailActorSceneNode &doorDummy(RetailVehicle &v, RetailPlayerDoor door, const char *read) {
    const auto &pooled = v.pooledScene();
    if (door == RetailPlayerDoor::left) {
        if (!pooled.leftDoor)
            nullDereference(std::string("PlayerTest::moveTo 0x3023a6: the Vehicle's left door dummy (+316) ") + read);
        return *pooled.leftDoor;
    }
    if (door == RetailPlayerDoor::right) {
        if (!pooled.rightDoor)
            nullDereference(std::string("PlayerTest::moveTo 0x3023b6: the Vehicle's right door dummy (+320) ") + read);
        return *pooled.rightDoor;
    }
    throw std::logic_error(std::string("PlayerTest::moveTo: ") + read + " of no door (the original reads +316 / +320).");
}
} // namespace

// ISceneNode::getAbsolutePosition 0x273b3d (vt+0xb8): AbsoluteTransformation (+0x24) words +0x54 / +0x58 / +0x5c,
// elements 12, 13, 14.
std::array<float, 3> RetailWorldPlayerFrame::doorPosition(RetailPlayerObjectWord word, RetailPlayerDoor door) {
    const auto &m = doorDummy(vehicle(word, "PlayerTest::moveTo 0x302361"), door, "vt+0xb8 getAbsolutePosition")
                        .absolute();
    return {m[12], m[13], m[14]};
}

// Vehicle::isDoorClear(left, PlayerTest +184) 0x30a731 (0x302448 / 0x302454 `ldr r2, [r7, r6]`, r6 = 0xb8): +184
// is the Player Character's collisionBody (+180 of the Character base: its RetailCharacterPhysics body; NULL
// without one). A NULL door dummy is RetailVehicle::isDoorClear's own explicit stop (unreachable here: moveTo
// read both dummies first).
bool RetailWorldPlayerFrame::isDoorClear(RetailPlayerObjectWord word, bool left) {
    auto &p = player("Vehicle::isDoorClear 0x30a731");
    auto &v = vehicle(word, "Vehicle::isDoorClear 0x30a731");
    auto *physics = p.characterPhysics();
    b2Body *body = physics ? physics->actor().body() : nullptr; // PlayerTest +184
    return v.isDoorClear(left, body);
}

// ISceneNode::getAbsoluteTransformation 0x272875 (vt+0x38: `adds r0, #0x24`, the AbsoluteTransformation), copied
// (CMatrix4(m, EM4CONST_COPY) 0x1ceb29); PlayerTest::moveTo reads elements 4, 5, 6 of the copy (sp+0x38..0x40).
std::array<float, 3> RetailWorldPlayerFrame::doorFront(RetailPlayerObjectWord word, RetailPlayerDoor door) {
    const auto &m = doorDummy(vehicle(word, "PlayerTest::moveTo 0x302361"), door,
                              "vt+0x38 getAbsoluteTransformation (0x302534)")
                        .absolute();
    return {m[4], m[5], m[6]};
}

void RetailWorldPlayerFrame::onObjectKilled(RetailLevelObject *target) {
    if (!target)
        nullDereference("PlayerTest::onObjectKilled 0x304c16: the killed object's byte +36");
    retailPlayerOnObjectKilled(*target, {o.events(), o.sound, o.random});
}

bool RetailWorldPlayerFrame::orientTowards(const RetailActorHeadingPoint &direction) {
    return retailPlayerOrientTowards(player("PlayerTest::orientTowards 0x302241"), direction);
}

void RetailWorldPlayerFrame::vehicleStop(RetailPlayerObjectWord word) { vehicle(word, "Vehicle::Stop 0x309ead").stop(); }

// The Character +188 field as Character code reads it: the K20 seat view of the Vehicle the word holds.
std::shared_ptr<RetailCharacterVehicle> RetailWorldPlayerFrame::vehicleObject(RetailPlayerObjectWord word) {
    auto &v = vehicle(word, "PlayerTest::getVehicle 0x301231");
    if (!o.seat)
        throw std::logic_error("PlayerTest::getVehicle 0x301231: no K20 seat owner for the Vehicle.");
    auto seat = o.seat(v);
    if (!seat)
        throw std::logic_error("PlayerTest::getVehicle 0x301231: the K20 seat owner gave no seat for object word " +
                               std::to_string(word.id()) + ".");
    return seat;
}

// Character::setVehicle(Vehicle*) by identity (OG-255): the Player's object word of the Vehicle behind the
// seat (K20). A spawned Vehicle (SpawnGameObject 0x315a15 deleted its name) is held like a placed one.
RetailPlayerObjectWord RetailWorldPlayerFrame::vehicleWord(const RetailCharacterVehicle *seat) {
    if (!seat)
        return {};
    auto &v = o.seats.vehicle(const_cast<RetailCharacterVehicle &>(*seat));
    return player("PlayerTest::setVehicle 0x301f01").objectWords().word(v);
}

// Character::ready 0x2f26ad on PlayerTest +4 (switchAnim combat cases).
void RetailWorldPlayerFrame::ready(float speed) {
    retailCharacterReady(o.combat.playerCombat(player("Character::ready 0x2f26ad")), speed);
}

// PlayerTest::applyDamage 0x30142d: CControlManager::exitSniping(!isInCinematic()) 0x32d45d.
void RetailWorldPlayerFrame::exitSniping(bool changeCamera) { o.controls().exitSniping(changeCamera); }

// Vehicle vt+0x84 applyDamage(int, LevelObject*, bool) 0x30a2e1: its body reads only the amount.
void RetailWorldPlayerFrame::vehicleApplyDamage(RetailPlayerObjectWord word, std::int32_t amount, RetailLevelObject *,
                                                bool) {
    vehicle(word, "Vehicle::applyDamage 0x30a2e1").applyDamage(amount);
}

// PlayerTest::setVehicle 0x301f22..0x301f4e (a newly used Vehicle).
void RetailWorldPlayerFrame::retypeUsedVehicle(RetailPlayerObjectWord word) {
    auto &v = vehicle(word, "PlayerTest::setVehicle 0x301f01");
    auto *lists = o.gom ? o.gom() : nullptr;
    if (!lists) // GameObjectManager s_gom (0x301f2c `ldr r5, [r4]`) before GameObjectManager::Setup
        nullDereference("PlayerTest::setVehicle 0x301f38: GameObjectManager::RemoveGameObjectOfType on a NULL s_gom");
    lists->removeGameObjectOfType(v.getSpawnType()); // RemoveGameObjectOfType 0x314f01(vt+0x24)
    lists->addGameObjectOfType(11);                  // AddGameObjectOfType 0x314eed(11)
    v.setSpawnType(11);                              // vt+0x20
}

// PlayerTest::setLastUsedVehicle 0x301ebd: the previous Vehicle's flags344 bit 0x10000 -> rent(false).
void RetailWorldPlayerFrame::releaseRentedVehicle(RetailPlayerObjectWord previous) {
    auto &v = vehicle(previous, "PlayerTest::setLastUsedVehicle 0x301ebd");
    if (!(v.aiFlags() & rentedFlag))
        return;
    // Vehicle::rent(false) 0x308129: flags344 &= 0xfffeffff; showHighlight(-1) 0x316d09;
    // ScriptManager::displayOnMinimap(this, false, true) 0x33e975.
    v.aiFlags() &= ~rentedFlag;
    v.showHighlight(-1);
    retailScriptManagerDisplayOnMinimap(o.minimap ? o.minimap() : nullptr, v, false, true);
}

// PlayerTest::switchContext 0x301a75 (save): SaveGame game; game.SampleAndSave(GetDefaultFilename()).
void RetailWorldPlayerFrame::sampleAndSave() {
    RetailSaveGame game(o.files, o.saveSource);
    (void)game.sampleAndSave();
}

bool RetailWorldPlayerFrame::switchCombatAnimation() {
    return retailCharacterSwitchCombatAnimation(
        o.combat.playerCombat(player("Character::switchCombatAnimation 0x2f517d")));
}
