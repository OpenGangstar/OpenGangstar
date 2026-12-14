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
    float dot = right[0] * n[0] + right[1] * n[1];
    dot = dot + right[2] * n[2];
    // dot * (700.0f * unknown336) (0x3022a6..0x3022b0), then * -DEGTORAD (0xbc8efa35).
    const float turn = dot * (700.0f * player.unknown336);
    const float angle = turn * -0.0174532924f;
    // sceneNode (+16) vt+0xa8 getRotation, quaternion().set(0, 0, angle) 0x2185c9, operator* 0x24eb35,
    // sceneNode vt+0xac setRotation (the node's own rotation; no LevelObject::SetRotation).
    auto *scene = player.sceneNode();
    if (!scene)
        nullDereference("PlayerTest::orientTowards 0x3022b4: sceneNode (+16) getRotation");
    auto &node = scene->root();
    const auto rotation = node.rotation();
    node.setRotation(retailActorQuaternionMultiply(rotation, retailSceneYawQuaternion(angle)));
    // facing (Character +0x38) = GetFront() (vt+0x3c, the cached absolute matrix).
    const auto front = player.getFront();
    player.facing = {front[0], front[1], front[2]};
    // 0x302312..0x302338: dot < 0.01f (0x3c23d70a) && dot > -0.01f (0xbc23d70a).
    return dot < 0.01f && dot > -0.01f;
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
// current animation is not -1 and the AnimationInfo is bound).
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

// PlayerTest::moveTo(Vehicle const&) 0x302361: GetPosition and the door dummies' (+316 then +320, both
// dereferenced: vt+0xb8 getAbsolutePosition) positions and distances are reads; then (OG-273)
// Vehicle::isDoorClear(false, PlayerTest +184) 0x302448 and isDoorClear(true, +184) 0x302454 over the
// native RetailVehicle::isDoorClear. +184 is the Player Character's collisionBody (+180 of the
// Character base: its RetailCharacterPhysics body; NULL without one). The body after them (the door
// choice, the +324 store, getSpecificAnimation / setAnim / orientTowards / initDriving / isFacingTarget /
// updatePosition) is not ported here.
bool RetailWorldPlayerFrame::moveTo(RetailPlayerObjectWord word) {
    auto &p = player("PlayerTest::moveTo 0x302361");
    auto &v = vehicle(word, "PlayerTest::moveTo 0x302361");
    const auto &doors = v.pooledScene();
    if (!doors.leftDoor)
        nullDereference("PlayerTest::moveTo 0x3023a6: the Vehicle's left door dummy (+316) getAbsolutePosition");
    if (!doors.rightDoor)
        nullDereference("PlayerTest::moveTo 0x3023b6: the Vehicle's right door dummy (+320) getAbsolutePosition");
    auto *physics = p.characterPhysics();
    b2Body *body = physics ? physics->actor().body() : nullptr; // PlayerTest +184
    const bool rightClear = v.isDoorClear(false, body);
    const bool leftClear = v.isDoorClear(true, body);
    throw std::logic_error(std::string("PlayerTest::moveTo 0x30245a: the body after Vehicle::isDoorClear (right ") +
                           (rightClear ? "clear" : "blocked") + ", left " + (leftClear ? "clear" : "blocked") +
                           "; the door choice, the +324 store, setAnim / orientTowards / initDriving) is unported "
                           "(K05 PlayerTest::moveTo remainder).");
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
