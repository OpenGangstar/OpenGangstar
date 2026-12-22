#pragma once

// OG-203 (HOST_INVENTORY.md cluster K05): RetailWorldPlayerFrame, the production K05 part of the
// Player host facade (RetailWorldPlayerParts::frame, world_host_player.h): the callees of
// PlayerTest::Update 0x304ec9 / updateAnim 0x303fe9 / setAnim 0x3018d1 / move 0x3026b9 /
// applyDamage 0x30142d / setVehicle 0x301f01 / switchContext 0x301a75 that RetailPlayerObject
// forwards to RetailPlayerObjectHost, each over its native owner:
//
//   processWantedLevel     WantedLevelManager::getInstance 0x2dba05 +8 = 0 (0x30502a), then
//                          _processWantedLevel 0x342e05 (the session's manager and K32 wanted host)
//   controlsUpdate         CControlManager::update 0x32d72d (RetailControlManager::update)
//   cameraPosition         CameraManager::getPosition 0x331ff1 (RetailCameraManager::position)
//   updateAnimation        Character::updateAnimation 0x2f3489 (retailCharacterUpdateAnimation,
//                          world_host_npc.h) over the Player's AnimationInfo (+164) and the K04
//                          context scene's animator (its pose evaluator); OG-625: that overload is the
//                          RetailCharacterBoundAnimation host of the one body (retail_character.h
//                          retailCharacterUpdateAnimation(RetailCharacterAnimationHost &, float))
//   rootBonePosition       ISceneNode::getPosition 0x272a2d of the AnimationInfo root (+168)
//   raiseNpcVehicleEvent   EventManager::raise 0x35494d(EvNPCVehicle 19 {type +8, Vehicle +12})
//   vehicleIsDead          Vehicle vt+0x54 isDead 0x307b71 (RetailVehicle::isDead)
//   moveTo                 PlayerTest::moveTo 0x302361 (OG-603): the one body, RetailPlayer::moveTo over the
//                          Player (RetailPlayerObject::moveToVehicle), with this part's door reads
//                          (RetailPlayerMoveToDoors) over the Vehicle the word holds:
//     doorPosition         ISceneNode::getAbsolutePosition 0x273b3d (vt+0xb8) of the door dummy +316 / +320:
//                          AbsoluteTransformation (+0x24) elements 12..14 (RetailActorSceneNode::absolute)
//     isDoorClear          Vehicle::isDoorClear 0x30a731 (OG-273 RetailVehicle::isDoorClear) with PlayerTest
//                          +184, the Player Character's collisionBody (its RetailCharacterPhysics body or NULL)
//     doorFront            ISceneNode::getAbsoluteTransformation 0x272875 (vt+0x38, `adds r0, #0x24`) of the
//                          door dummy, elements 4, 5, 6 of the CMatrix4 copy
//   onObjectKilled         PlayerTest::onObjectKilled 0x304c05 (ported here:
//                          retailPlayerOnObjectKilled)
//   orientTowards          PlayerTest::orientTowards 0x302241 (ported here: retailPlayerOrientTowards)
//   vehicleStop            Vehicle vt+0x70 Stop 0x309ead (RetailVehicle::stop)
//   vehicleObject          the Vehicle as the Character +188 seat: K20's RetailWorldAiSeats::
//                          npcVehicle (RetailWorldAi::npcVehicle in production)
//   vehicleWord            the Player's object word (OG-255) of the K20 RetailSpawnSeatVehicles
//                          Vehicle of a seat
//   ready                  Character::ready 0x2f26ad (retailCharacterReady over the Player's combat
//                          view, RetailPlayerCombatSource)
//   exitSniping            CControlManager::exitSniping 0x32d45d (RetailControlManager::exitSniping)
//   vehicleApplyDamage     Vehicle vt+0x84 applyDamage 0x30a2e1 (RetailVehicle::applyDamage; the
//                          original body reads neither the source nor the bypass flag)
//   retypeUsedVehicle      PlayerTest::setVehicle 0x301f24..0x301f4e: GameObjectManager::
//                          RemoveGameObjectOfType 0x314f01(vehicle vt+0x24 getSpawnType),
//                          AddGameObjectOfType 0x314eed(11), vehicle vt+0x20 setSpawnType(11)
//   releaseRentedVehicle   PlayerTest::setLastUsedVehicle 0x301ebd: flags344 bit 0x10000 set ->
//                          Vehicle::rent(false) 0x308129 (ported here: flags344 &= ~0x10000,
//                          LevelObject::showHighlight(-1) 0x316d09, ScriptManager::displayOnMinimap
//                          0x33e975(this, false, true))
//   sampleAndSave          SaveGame::SampleAndSave 0x344821(GetDefaultFilename()) (RetailSaveGame)
//   switchCombatAnimation  Character::switchCombatAnimation 0x2f517d
//                          (retailCharacterSwitchCombatAnimation over the combat view)
//
// OG-255: the Player's Vehicle words are object identities (retail_player_object_word.h), not names:
// the original holds the Vehicle* (Character +188, PlayerTest +312 / +316 / +368) and SpawnGameObject
// 0x315a15 deletes every spawned object's name. Each word resolves per call through the Player's
// RetailPlayerObjectWords (one word per GameObjectManager object identity, as the K20 / K21 views key
// them); the empty word is the original NULL dereference, a word whose object died or that is not a
// RetailVehicle throws.
//
// The other K05 rows of HOST_INVENTORY.md have production owners already and are not duplicated:
// RetailDirectPlayerHost (9) is RetailPlayerObject::ControllerHost (retail_player_object.cpp),
// RetailPlayerShop (3) is RetailWorldKindsHost::ShopView (world_host_kinds.cpp, K27). The Player's
// observer (RetailPlayerObserver) is a test callback, not a host interface (OG-338).
//
// Strict stops (explicit throws naming the original):
//   updateAnimation        a Player AnimationInfo whose scene operations the K04 part did not build
// The NULL door dummies are the original NULL dereferences (RetailPlayerNullDereference): +316 at 0x3023a6,
// +320 at 0x3023b6 (both read before the door choice), the chosen +324 at 0x302534 (vt+0x38).

#include "world_host_player.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>

class RetailActorAnimationBinding;
class RetailActorPose;
class RetailCameraManager;
class RetailControlManager;
class RetailEventManager;
class RetailGameObjectManagerLists;
class RetailMiniMap;
class RetailNpcVehicle;
class RetailPlayerCombatSource;
class RetailRandom48;
class RetailSaveSource;
class RetailSpawnSeatVehicles;
class RetailVehicle;
class RetailWantedLevelManager;
class ResourceFileSystem;

// PlayerTest::orientTowards(vector3d) 0x302241 on `player`: dot = GetRight() . direction.normalize();
// sceneNode->setRotation(sceneNode->getRotation() * quaternion().set(0, 0, dot * (700 * unknown336) *
// -DEGTORAD)); facing (Character +0x38) = GetFront(); returns -0.01 < dot < 0.01.
bool retailPlayerOrientTowards(RetailPlayerObject &player, const RetailActorHeadingPoint &direction);

// PlayerTest::onObjectKilled(LevelObject*) 0x304c05 (it reads no Player word). s_type[target byte +36]:
//   5 (NPC): NPC +428 selects the kill line (SoundManager +140 = 1, playEx(id, NULL, false, 1.0f, 0,
//            true, 1.0f, NULL), +140 = 0): 0 -> lrand48() % 2 == 1: 93; 1, 2 -> lrand48() % 3 == 1: 83,
//            == 2: 71; 3 -> lrand48() % 2 == 1: 77; then EvPlayer(22) with +8 = flags4 & 0x80 ?
//            (NPC +428 == 3 ? 7 : 0) : 1
//   3 (Vehicle): EvPlayer(22) with +8 = flags4 & 0x80 ? (Vehicle +240 == 3 ? 7 : 0) : 1
//   any other: nothing.
struct RetailPlayerKillOwners {
    RetailEventManager &events;  // Application +0x38
    RetailPlayerSoundPart &sound; // K12: SoundManager (the +140 bracketed playEx)
    RetailRandom48 &random;      // libc lrand48 (the application's stream)
};
void retailPlayerOnObjectKilled(RetailLevelObject &target, const RetailPlayerKillOwners &);
// OG-442: its NPC branch over the NPC's words (NPC +428 `kind`, LevelObject +4 `flags4`): the kill line through
// `playSound` (the bracketed playEx) and the returned EvPlayer(22) +8 state, for a caller without a RetailCharacter
// (CityRender's Characters).
std::int32_t retailPlayerOnKilledNpc(std::int32_t kind, std::uint32_t flags4,
                                     const std::function<void(std::int32_t)> &playSound, RetailRandom48 &random);

// What the part borrows. Each function resolves the current owner at the call, as the original
// resolves its singleton; all outlive the part.
struct RetailWorldPlayerFrameOwners {
    std::function<RetailPlayerObject *()> player;          // PlayerTest::GetPlayer 0x300dc9 (NULL before step 9)
    std::function<RetailGameObjectManagerLists *()> gom;   // GameObjectManager s_gom (NULL before step 2)
    std::function<RetailWantedLevelManager &()> wanted;    // WantedLevelManager::getInstance 0x2dba05
    std::function<void()> processWantedLevel;              // _processWantedLevel 0x342e05 on that manager
    std::function<RetailControlManager &()> controls;      // Application +0x48 CControlManager
    std::function<RetailEventManager &()> events;          // Application +0x38 EventManager
    RetailCameraManager &camera;                           // CameraManager
    // The animator of the K04 context scene behind the Player's AnimationInfo (the pose evaluator of
    // Character::updateAnimation; RetailWorldPlayerContext::pose in production). NULL: none built.
    std::function<std::shared_ptr<RetailActorPose>(const RetailActorAnimationBinding &)> pose;
    RetailPlayerCombatSource &combat;                      // the Player's Character combat view
    RetailPlayerSoundPart &sound;                          // K12 SoundManager
    RetailRandom48 &random;                                // libc lrand48
    std::function<RetailMiniMap *()> minimap;              // CHudManager +0x88 (possibly NULL)
    // K20: the Vehicle as a Character +188 seat (RetailWorldAiSeats::npcVehicle).
    std::function<std::shared_ptr<RetailNpcVehicle>(RetailVehicle &)> seat;
    RetailSpawnSeatVehicles &seats;                        // K20: the Vehicle behind a +188 seat
    const ResourceFileSystem &files;                       // SaveGame::GetDefaultFilename's directory
    RetailSaveSource &saveSource;                          // K41: what SaveGame::SampleAndSave reads
};

class RetailWorldPlayerFrame final : public RetailPlayerFramePart, public RetailPlayerMoveToDoors {
  public:
    explicit RetailWorldPlayerFrame(const RetailWorldPlayerFrameOwners &owners) : o(owners) {}
    RetailWorldPlayerFrame(const RetailWorldPlayerFrame &) = delete;
    RetailWorldPlayerFrame &operator=(const RetailWorldPlayerFrame &) = delete;

    void processWantedLevel() override;
    void controlsUpdate() override;
    RetailActorHeadingPoint cameraPosition() override;
    bool updateAnimation(float elapsed) override;
    RetailActorHeadingPoint rootBonePosition() override;
    void raiseNpcVehicleEvent(std::int32_t id, RetailPlayerObjectWord vehicle) override;
    bool vehicleIsDead(RetailPlayerObjectWord vehicle) override;
    bool moveTo(RetailPlayerObjectWord vehicle) override;
    void onObjectKilled(RetailLevelObject *target) override;
    bool orientTowards(const RetailActorHeadingPoint &direction) override;
    void vehicleStop(RetailPlayerObjectWord vehicle) override;
    std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord vehicle) override;
    RetailPlayerObjectWord vehicleWord(const RetailCharacterVehicle *) override;
    void ready(float speed) override;
    void exitSniping(bool changeCamera) override;
    void vehicleApplyDamage(RetailPlayerObjectWord vehicle, std::int32_t amount, RetailLevelObject *source,
                            bool bypassArmor) override;
    void retypeUsedVehicle(RetailPlayerObjectWord vehicle) override;
    void releaseRentedVehicle(RetailPlayerObjectWord previous) override;
    void sampleAndSave() override;
    bool switchCombatAnimation() override;
    // OG-603: PlayerTest::moveTo 0x302361's door reads (RetailPlayerMoveToDoors).
    std::array<float, 3> doorPosition(RetailPlayerObjectWord vehicle, RetailPlayerDoor door) override;
    bool isDoorClear(RetailPlayerObjectWord vehicle, bool left) override;
    std::array<float, 3> doorFront(RetailPlayerObjectWord vehicle, RetailPlayerDoor door) override;

    // OG-255: the Vehicle* a Player object word holds (the Player's RetailPlayerObjectWords). The empty
    // word throws RetailPlayerNullDereference; a dead object's word or a non-Vehicle throws std::logic_error.
    RetailVehicle &vehicle(RetailPlayerObjectWord word, const char *callee);

  private:
    RetailPlayerObject &player(const char *callee);
    RetailWorldPlayerFrameOwners o;
};
