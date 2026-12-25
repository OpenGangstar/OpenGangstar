#pragma once

// Canonical Player (OG-158): original PlayerTest (src/game/ai/PlayerTest.cpp, every function
// `matched`) layered on the OG-111 RetailCharacter. It COMPOSES the existing verified components
// instead of copying them:
//   * the OG-140 car-interaction state machine (`RetailPlayer`), whose Character words are bound to
//     this Character's one movement/animation state (RetailPlayerCharacterWords);
//   * the OG-018 direct player controller (`RetailDirectPlayerController`) for the scripted
//     walk/run wrappers, over the same RetailDirectPlayerState;
//   * the OG-153 `RetailWeaponManager` (getWeapon is its getCurrentWeapon) and the PlayerTest
//     weapon/cash words (`RetailPlayerWeaponState`);
//   * the OG-111 Character functions (setAnimation, getSpecificAnimation, turnToward,
//     checkForWeaponReload, CheckDestination, collisions) and the actor floor/position components.
// Unported callees are required RetailPlayerObjectHost methods naming their original addresses;
// none has a default. See PLAYER.md.

#include "retail_actor_controller.h"
#include "retail_actor_floor.h"
#include "retail_character.h"
#include "retail_character_target.h"
#include "retail_factions.h"
#include "retail_player.h"
#include "retail_player_object_word.h"
#include "retail_weapon_manager.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class RetailPlayerObject;
class RetailActorAnimationBinding;
class RetailGameObjectManagerLists;

// PhysicAttributes material constants the Player reads (MATERIAL_TYPE_CLIFF .data 0x4b5964 = 5,
// MATERIAL_TYPE_WATER 0x4b5968 = 6; MATERIAL_TYPE_DEATH_WATER is RetailCharacterGlobals). LoadArrays
// reads all three from the navigation file. ONE application-owned instance.
struct RetailPlayerGlobals {
    // MATERIAL_TYPE_CLIFF / _WATER: the world session's runtime table (retail_physic_material_types.h).
    const RetailPhysicMaterialTypes *materialTypes = &retailPhysicMaterialTypeDefaults();
};

// The animator AnimationInfo (+164..+176) switchContext keeps per context (contextAnimations[]):
// the binding bindAnimation0x2f23fd produced over this Character's clock, and its shadow node.
struct RetailPlayerContextAnimation {
    RetailActorAnimationBinding *binding = nullptr;
    RetailActorSceneNode *shadow = nullptr;
};

// A Shop (closestShop +320) as Update reads it.
class RetailPlayerShop {
  public:
    virtual ~RetailPlayerShop() = default;
    virtual std::int32_t radius() = 0;                     // Shop::getRadius
    virtual RetailActorHeadingPoint position() = 0;        // LevelObject vt+0x30 GetPosition
    virtual void trigger(bool on) = 0;                     // Shop::trigger
};

// Observation of the natively ported callees the Player reaches (CheckDestination,
// checkForWeaponReload, resetCollisions, removeCollisions, GetHeight, Weapon::show/hide). It has no
// effect on behaviour and no original counterpart: a test callback, not a host interface (OG-338);
// production leaves it empty.
using RetailPlayerObserver = std::function<void(std::string_view callee)>;

// Every unported world callee, named after the original. The car-interaction callees are the
// inherited OG-140 RetailPlayerHost methods; the Player answers that interface's self calls
// (setAnimation on itself, setAnim, hide/showMesh, collisions, the weapon, setVehicle, ...) itself
// and forwards the rest here.
class RetailPlayerObjectHost : public RetailPlayerHost {
  public:
    // ---- frame
    virtual std::int32_t realTime() = 0;                   // IrrlichtDevice timer getRealTime
    virtual void processWantedLevel() = 0;                 // WantedLevelManager +8 = 0; _processWantedLevel
    virtual void controlsUpdate() = 0;                     // CControlManager::update
    virtual bool hudIsNearShop() = 0;                      // CHudManager::isNearShop
    virtual void hudNearShop() = 0;                        // CHudManager::nearShop
    virtual void hudNotNearShop() = 0;                     // CHudManager::notNearShop
    virtual RetailActorHeadingPoint cameraPosition() = 0;  // CameraManager::getPosition 0x331ff1
    // Character::updateAnimation 0x2f3489 on this Player (PlayerTest::updateAnim 0x303fe9 calls it when the current
    // animation is not -1 and the AnimationInfo is bound). OG-625: ported; the one body is retailCharacterUpdateAnimation
    // (retail_character.h) over a RetailCharacterAnimationHost: the world session's RetailWorldPlayerFrame::updateAnimation
    // runs it through world_host_npc.h's retailCharacterUpdateAnimation(RetailCharacter &, ...) (the
    // RetailCharacterBoundAnimation host over the Player's AnimationInfo and +180 body), CityRender through its
    // CityPlayerAnimationHost. Returns isAnimationLastFrame (true: the animation reached its end, so updateAnim
    // calls switchAnim).
    virtual bool updateAnimation(float elapsed) = 0;
    // ISceneNode::getPosition of the AnimationInfo root node (+168, the actor's root bone).
    virtual RetailActorHeadingPoint rootBonePosition() = 0;
    // EventManager::raise(EvNPCVehicle(10, +312)) 0x35494d. OG-594: these two and orientTowards are also
    // RetailPlayerHost callees (RetailPlayer::updateMoveTo / moveTo); a Player host must answer them.
    void raiseNpcVehicleEvent(std::int32_t id, RetailPlayerObjectWord vehicle) override = 0;
    bool vehicleIsDead(RetailPlayerObjectWord vehicle) override = 0;  // Vehicle vt+0x54 isDead
    // PlayerTest::moveTo 0x302361 as the Update move-to block calls it (RetailPlayer::updateMoveTo's
    // RetailPlayerHost::runMoveTo, which this Player's CarHost forwards here). OG-603: the owner of the
    // Player's Vehicle words answers it; the world session (RetailWorldPlayerFrame::moveTo) runs the one body,
    // RetailPlayerObject::moveToVehicle, over its door reads (RetailPlayerMoveToDoors).
    virtual bool moveTo(RetailPlayerObjectWord vehicle) = 0;
    virtual void onObjectKilled(RetailLevelObject *target) = 0;  // PlayerTest::onObjectKilled 0x304c05
    // The callees of PlayerTest::_SetTarget 0x301261 (OG-170: ported as RetailPlayerObject::
    // setPlayerTarget over setRetailPlayerTarget, retail_character_target.h): NPC::notifyTargeted
    // 0x2fedad, CameraManager::getInstance 0x332539 (its mode +0x10 and enterMode 0x3322bd),
    // Character::goToCombatIdle 0x2f2581 on this Player (OG-143 retailCharacterGoToCombatIdle over
    // the Player's combat view in production) and Lock::getInstance 0x2fd1cd / Lock::setTarget
    // 0x2fd205. Each call resolves the current singleton, as the original does.
    // RetailPlayerHost::setTarget(bool) (the OG-140 `_SetTarget(0, camera)`) is answered by the
    // Player itself and never reaches this host.
    virtual RetailPlayerTargetHost &targetWorld() = 0;
    bool orientTowards(const RetailActorHeadingPoint &direction) override = 0; // 0x302241
    void vehicleStop(RetailPlayerObjectWord vehicle) override = 0; // Vehicle vt+0x70 Stop (also teleportTo's)
    // OG-179: the teleportTo / ResetPlayerTest callees the Player forwards (the inherited
    // RetailPlayerHost methods; the Player answers facing, camera offset, scene rotation, SetPosition
    // and GetPosition itself): GS3DStuff::s_vehicle = 0, CHudManager::walking 0x323b01 and
    // PhysicAttributes::Init 0x3200f9 (unported: its PhysicInfo triangle state and
    // UpdateEdgesCollisions are not RetailCharacterPhysics state).
    void clearDoorVehicle() override = 0;
    void hudWalking() override = 0;
    void initPhysicAttributes(std::uint16_t material, std::uint16_t triangle,
                              const std::array<float, 3> &position) override = 0;
    // OG-255: the Vehicle seat of an object word (and back): the Character +188 field for Character
    // code. vehicleObject of the empty word is not asked (getVehicle answers NULL itself);
    // vehicleWord(NULL) is the empty word.
    virtual std::shared_ptr<RetailCharacterVehicle> vehicleObject(RetailPlayerObjectWord vehicle) = 0;
    virtual RetailPlayerObjectWord vehicleWord(const RetailCharacterVehicle *) = 0;
    virtual void ready(float speed) = 0;                         // Character::ready 0x2f26ad (OG-143)
    // ---- applyDamage 0x30142d
    virtual void exitSniping(bool changeCamera) = 0;             // CControlManager::exitSniping
    virtual void vehicleApplyDamage(RetailPlayerObjectWord vehicle, std::int32_t amount, RetailLevelObject *source,
                                    bool bypassArmor) = 0;       // Vehicle vt+0x84 applyDamage
    virtual void recordDamage(std::int32_t amount) = 0;          // AchievementManager::recordDamage
    // ---- setVehicle 0x301f01 (the GOM spawn-type bookkeeping of a newly used vehicle):
    // RemoveGameObjectOfType(vehicle->getSpawnType()), AddGameObjectOfType(11), setSpawnType(11).
    virtual void retypeUsedVehicle(RetailPlayerObjectWord vehicle) = 0;
    // setLastUsedVehicle 0x301ebd: previous->rent(false) when its flags344 bit 0x10000 is set.
    virtual void releaseRentedVehicle(RetailPlayerObjectWord previous) = 0;
    // ---- ctor 0x303701
    // new PhysicAttributes(1, 0) 0x31b29d with this Character's height owner.
    virtual std::unique_ptr<RetailCharacterPhysics> createPhysicAttributes(RetailPhysicsOwnerState &) = 0;
    // (Factions::init 0x2fbf79 is RetailFactions::init on RetailPlayerWorld::factions, OG-170.)
    // ---- switchContext 0x301a75
    virtual void freezeRunningScripts(std::int32_t context) = 0; // ScriptManager::freezeRunningScripts(0, context)
    virtual void unlockFrozenScripts() = 0;                      // ScriptManager::unlockFrozenScripts
    virtual void resetWantedLevel() = 0;                         // WantedLevelManager::resetWantedLevel
    // CColladaDatabase::constructScene(filename, DefaultFactory); a NULL filename is the original
    // context outside 0..1 (constructScene(NULL)).
    virtual std::shared_ptr<RetailActorScene> constructContextScene(const char *filename) = 0;
    // Character::bindAnimation0x2f23fd("Bip01-node", AnimationInfo, 0) over the new scene.
    virtual RetailPlayerContextAnimation bindContextAnimation(RetailActorScene &, const char *bone) = 0;
    // OG-170: the new context scene's preparation runs natively in switchContext
    // (setRetailActorMaterialFlag 16/2/4, setRetailActorColor x4, retailCleanNode) except these two
    // renderer callees, whose state (texture-layer filtering, automatic culling) RetailActorScene
    // does not model:
    // GS3DStuff::SetMaterialFiltering 0x2dc4a9(sceneNode, bilinear, trilinear): every node's
    // materials' texture layers (filter bytes +0x24 / +0x25, LOD bias +0x2c), recursively.
    virtual void setContextMaterialFiltering(RetailActorScene &, bool bilinear, bool trilinear) = 0;
    // GS3DStuff::SetCulling 0x2dc079(sceneNode, type): ISceneNode::setAutomaticCulling on the node
    // and, recursively, every child.
    virtual void setContextCulling(RetailActorScene &, std::int32_t type) = 0;
    // delete collisionBody->data; data = new Box2DUserInfo(this, GS3DStuff::FindAMesh(scene)).
    virtual void bindBodyUserData(RetailActorScene &) = 0;
    virtual void hudSwitchWeapon(std::int32_t id) = 0;           // CHudManager::switchWeapon(int) 0x323d19
    virtual void hudShowCash(bool show) = 0;                     // CHudManager::showCash
    // The sky block: getSkyBoxTexture / getSkyBox material compare, setSkyColor, setMaterialTexture,
    // notifyMaterialChanged (jail = context 1).
    virtual void updateContextSky(bool jail) = 0;
    virtual void setMap(std::int32_t type) = 0;                  // Map::setMap
    virtual void retroEffect(bool enabled) = 0;                  // CHudManager::retroEffect
    virtual void sampleAndSave() = 0;                            // SaveGame::SampleAndSave(GetDefaultFilename())
    // Character::switchCombatAnimation 0x2f517d (OG-143 retailCharacterSwitchCombatAnimation over
    // the Player's combat view in production).
    bool switchCombatAnimation() override = 0;
};

// Borrowed owners; all outlive the Player.
struct RetailPlayerWorld {
    RetailCharacterWorld &character;
    RetailPlayerGlobals &globals;
    RetailPlayerObjectHost &host;
    RetailWeaponManager &weapons;
    // PlayerTest +428 (context): the ONE word RetailWeaponAmmo borrows (character.ammo).
    std::int32_t &context;
    RetailPhysicsOwnerState &owner; // this Player's physics identity (the contact filter's player)
    RetailFactions &factions;       // Factions::s_factions (the ctor runs Factions::init, OG-170)
};

// OG-275: the callees of PlayerTest::Respawn 0x3049e5 that are neither the Player's own functions nor
// RetailPlayerObjectHost methods. None has a default.
class RetailPlayerRespawnHost {
  public:
    virtual ~RetailPlayerRespawnHost() = default;
    // GameObjectManager::s_gom (NULL before GameObjectManager::Setup): Respawn walks its list 2
    // (getObjectList(2) 0x314f25, GameObjectList::GetFirst 0x314b85, then the LevelObject +0xc chain).
    virtual RetailGameObjectManagerLists *gameObjectLists() = 0;
    // The four virtual reads PlayerTest::teleportTo 0x304895 makes on its `LevelObject const*`
    // destination (GetRotation vt+0x34, GetPosition vt+0x30, GetMatID vt+0x28, GetTriID vt+0x2c).
    virtual RetailPlayerTeleportTarget teleportTarget(RetailLevelObject &destination) = 0;
    // PlayerTest::switchWeapon(bool) 0x3016b5's CHudManager / Character / NPC callees (K14).
    virtual RetailPlayerWeaponHost &playerWeapons() = 0;
};

// OG-255: the object words of the production Player (retail_player_object_word.h). A word names one
// shared-ownership identity of a LevelObject (the GameObjectManager's / GS3DStuff's objects, as the K20 /
// K21 RetailObjectViews key them): the address AND the control block weak_from_this names. It is issued
// once per identity and never re-used, so a word whose object died never answers another object that
// took its address (the original word would dangle; ~Vehicle 0x3114e6 clears the Player's words first).
class RetailPlayerObjectWords {
  public:
    // The word of `object` (the same word for the same identity). An object no shared owner holds throws.
    RetailPlayerObjectWord word(RetailLevelObject &object);
    // NULL is the empty word.
    RetailPlayerObjectWord word(RetailLevelObject *object) { return object ? word(*object) : RetailPlayerObjectWord{}; }
    // The object of a word; NULL for the empty word. A word this issuer never issued, or whose object
    // died, throws std::logic_error naming `callee`.
    RetailLevelObject *object(RetailPlayerObjectWord, const char *callee) const;
    // As object(); the empty word throws RetailPlayerNullDereference (the original NULL dereference).
    RetailLevelObject &require(RetailPlayerObjectWord, const char *callee) const;
    // The original's pointer compare of a held field with `object` (no dereference): false for the
    // empty word, a NULL object, a word this issuer never issued and a word whose object died.
    bool holds(RetailPlayerObjectWord, const RetailLevelObject *object) const;
    // OG-661: the same compare by the object's shared ownership alone, which still identifies it inside its own
    // destructor, where holds() is already false. For ~Vehicle's compares: a false there would skip the Player's block.
    bool names(RetailPlayerObjectWord, const RetailLevelObject &object) const;
    std::size_t issuedCount() const { return entries.size(); }

  private:
    struct Entry {
        std::uint64_t id = 0;
        const RetailLevelObject *address = nullptr;
        std::weak_ptr<RetailLevelObject> identity;
    };
    std::vector<Entry> entries; // live identities (an expired one is dropped when the next word is issued)
    std::uint64_t next = 0;
};

// OG-603: the three door reads of PlayerTest::moveTo 0x302361 (the RetailPlayerHost callees doorPosition,
// isDoorClear and doorFront), answered by the owner of the Player's Vehicle words (the world session's K05
// RetailWorldPlayerFrame). RetailPlayerObject::moveToVehicle binds one for the duration of the body.
class RetailPlayerMoveToDoors {
  public:
    virtual ~RetailPlayerMoveToDoors() = default;
    // ISceneNode vt+0xb8 getAbsolutePosition of the Vehicle's door dummy (+316 left / +320 right).
    virtual std::array<float, 3> doorPosition(RetailPlayerObjectWord vehicle, RetailPlayerDoor door) = 0;
    // Vehicle::isDoorClear 0x30a731(left, PlayerTest +184: the Player's collisionBody).
    virtual bool isDoorClear(RetailPlayerObjectWord vehicle, bool left) = 0;
    // ISceneNode vt+0x38 getAbsoluteTransformation of the door dummy, elements 4, 5, 6.
    virtual std::array<float, 3> doorFront(RetailPlayerObjectWord vehicle, RetailPlayerDoor door) = 0;
};

class RetailPlayerObject : public RetailCharacter {
  public:
    // PlayerTest(b2World*) 0x303701.
    RetailPlayerObject(RetailPlayerWorld &, b2World &);
    ~RetailPlayerObject() override;

    // ---- PlayerTest functions
    void update();                                     // Update 0x304ec9
    void move(float direction, float magnitude);       // move 0x3026b9 (OG-643: the one body, retailPlayerMove)
    void updateAnim(float elapsed);                    // updateAnim 0x303fe9
    void updateSceneNode();                            // UpdateSceneNode 0x302685
    void switchContext(std::int32_t context, bool save); // switchContext 0x301a75
    void setAnim(std::int32_t id, bool loop, bool force, bool mirror, float speed); // 0x3018d1
    void playCurAnimFromStart();                       // 0x3010d5 (Character::resetAnimation)
    void stopMoving(bool fast);                        // 0x3019c9
    void setSpeedFromBody();                           // SetSpeed 0x301f69
    void hideMesh();                                   // 0x300d85
    void showMesh();                                   // 0x301595
    void onTargetCancelled();                          // 0x301569
    // OG-603: PlayerTest::moveTo 0x302361 on this Player (the one body, RetailPlayer::moveTo over this
    // Character), its door reads answered by `doors` (the owner of the Vehicle words) while it runs.
    bool moveToVehicle(RetailPlayerObjectWord vehicle, RetailPlayerMoveToDoors &doors);
    // OG-603: PlayerTest::Update's move-to block 0x3052cc..0x305354 (RetailPlayer::updateMoveTo over this
    // Character; update() runs it): its PlayerTest::moveTo is RetailPlayerObjectHost::moveTo.
    void updateMoveTo();
    bool isFacingTarget();                             // 0x3025cd
    std::int32_t getAmbientSound() const;              // 0x300e0d
    // PlayerTest::clearPhotoTargets 0x301061: the +0x1e4 irr::core::array's clear() (operator delete
    // of the data; data / allocated / used = 0; is_sorted +0x1f1 = 1). Called on the Player by
    // Respawn 0x304b9c, Mission::end 0x3369e2, Mission::fail 0x335dd4 (the K30 RetailWorldMissionHost
    // row), MissionConditionPhotographQuickly::evaluate 0x337486 and COnFootControlHandler::
    // onKeyboardEvent 0x32eada.
    void clearPhotoTargets();
    void setClosestShop(RetailPlayerShop *);           // 0x301091
    // PlayerTest::_SetTarget 0x301261 (OG-170): setRetailPlayerTarget over the common Character
    // target (+264), flags240, the lock bytes lockRequested +353 / targetLocked +354 /
    // lockUpdatePending +355 and RetailPlayerObjectHost::targetWorld. NULL is `_SetTarget(0, ...)`.
    void setPlayerTarget(const std::shared_ptr<RetailLevelObject> &replacement, bool changeCamera);
    // PlayerTest::startDriving 0x303ab9 (OG-140 RetailPlayer::startDriving over this Player): what
    // CControlManager::enterCar calls; RetailPlayerObjectHost::enterCar must call it.
    void startDriving();
    // PlayerTest::stopDriving 0x304701 (CDrivingControlHandler's exit press calls it).
    void stopDriving(std::int32_t state, bool left);
    // PlayerTest::initDriving 0x301911 (OG-140 RetailPlayer::initDriving over this Player): what
    // COnFootControlHandler::handleEnterCarPressed calls (OG-213 K25 RetailWorldControlsFoot).
    void initDriving(bool value);
    // q = quaternion(0, 0, 0, 1).rotationFromTo((0, 0, 1), scene node vt+0x38 absolute words
    // +0x20..+0x28) 0x2f03a1; SetRotation(q * GetRotation()) (operator* 0x24eb35). The shared body of
    // PlayerTest::switchAnim cases 7/8/13..16 (RetailPlayerHost::alignRotationToSceneUp) and
    // CDrivingControlHandler::onEvent's no-door exit 0x32e258..0x32e2aa (K25). A NULL scene node throws.
    void alignRotationToSceneUp();
    // PlayerTest::finishedStopDriving 0x301df9 (OG-140 RetailPlayer::finishedStopDriving over this
    // Player): what the Script VM's playerFinishedStopDriving calls (OG-223 K36 RetailWorldScriptPlayer).
    void finishedStopDriving();
    // PlayerTest::teleportTo 0x304895 (OG-179: RetailPlayer::teleportTo over this Player).
    void teleportTo(const RetailPlayerTeleportTarget &destination);
    // OG-275: PlayerTest::Respawn 0x3049e5 (SaveGame::LoadAndApply block 4 calls it on GetPlayer()).
    // Verified against the original ARM execution (port/build/reviews/OG-275/og275_oracle.py):
    //   EventManager::raise(EvPlayer(22, 11)); flags240 (+0xf0) = 0; +0x1a8 byte = 0;
    //   _SetTarget(0, false); WantedLevelManager +8 = 0, _processWantedLevel;
    //   health (+0xe0) = getMaxHealth() (vt+0x4c);
    //   Character +188 set: door (+324) = 0; CControlManager::exitCar(true); setVehicle(NULL) (vt+0x10);
    //     lastUsedVehicle (+316) = 0 (a plain store, no rent release); +372 = 0; ResetPlayerTest(false);
    //     SoundManager +140 = 1, playEx(GetPlayer()->getAmbientSound(), NULL, true, ...), +140 = 0;
    //   the metatype-125 object of GameObjectManager list 2 nearest to GetPosition() (squared distance
    //     (dx*dx + dy*dy) + dz*dz; the first one, then only a strictly smaller distance replaces it):
    //     teleportTo(it) when there is one;
    //   Weapon::show(getWeapon()); switchWeapon(true); CControlManager::unlock; clearPhotoTargets;
    //   Factions::init; setAnimation(-1, 1.0f, false, false, false) and (165, ...) (vt+0xa0, the ids
    //   as given); nextAnimation (+0xf8) = -1.
    // The destination's four reads are taken before teleportTo runs (they have no side effect).
    void respawn(RetailPlayerRespawnHost &);

    // ---- virtual slots
    virtual void stop();                               // PlayerTest::Stop 0x301a3d (vt+0x14)
    void setVehicle(std::shared_ptr<RetailCharacterVehicle>) override; // 0x301f01 (by word below)
    std::shared_ptr<RetailCharacterVehicle> getVehicle() override;     // 0x301231
    void clean() override;                                              // Character::clean 0x2f3039
    void applyDamage(std::int32_t amount, RetailLevelObject *source, bool bypassArmor) override; // 0x30142d
    void walkToLocation(const RetailActorHeadingPoint &) override;     // 0x301535
    void runToLocation(const RetailActorHeadingPoint &) override;      // 0x3014ed
    RetailWeapon *getWeapon() override;                                 // 0x301745
    std::int32_t npcCategory428() override;            // never a Player read (NPC word): throws
    void setNpcHitByCar(bool) override;                // never a Player call (NPC): throws
    void setPlayerHitByCar() override { hitByCar384 = hitLockHeld = true; } // unknown384[0] = 1
    void clearPlayerHitByCar(); // switchCombatAnimation case 164 0x2f5542..0x2f5552: +0xc8 = 0, unknown384[0] = 0

    // OG-255: the Character vehicle field (+188) of the Player is the OG-140 word (carState().vehicle),
    // an object identity (retail_player_object_word.h); setVehicle/getVehicle resolve it through
    // RetailPlayerObjectHost::vehicleObject/vehicleWord.
    // PlayerTest::setVehicle 0x301f01 by identity: Character::setVehicle 0x2f14ad (the +188 store); then,
    // for a non-NULL Vehicle, when +316 != it (0x301f1e `cmp r3, r6`): the GOM retype of the new +188
    // (vt+0x24 getSpawnType, RemoveGameObjectOfType, AddGameObjectOfType(11), vt+0x20 setSpawnType(11));
    // then setLastUsedVehicle(it). A NULL Vehicle is the store only (0x301f16 `beq`).
    void setVehicleWord(RetailPlayerObjectWord);
    // PlayerTest::setLastUsedVehicle 0x301ebd: the previous +316 (when set) gets rent(false) through
    // RetailPlayerObjectHost::releaseRentedVehicle (its flags344 bit 0x10000 test), then +316 = value
    // (0x301ede `str r5, [r4, #0x13c]`).
    void setLastUsedVehicle(RetailPlayerObjectWord);
    bool hasVehicleWord() const { return static_cast<bool>(car.vehicle); }
    // OG-661: PlayerTest::getVehicle 0x301231 as the word it returns (the +188 word, or NULL in a cinematic while
    // +376 is clear and no blocking commands are skipped).
    RetailPlayerObjectWord getVehicleWord() const;
    // OG-661: ~Vehicle's two pointer compares: getVehicle() == vehicle (0x3114e0) and +368 == vehicle (0x3114f0).
    bool getVehicleIs(const RetailLevelObject &vehicle) const { return words.names(getVehicleWord(), vehicle); }
    bool moveTargetIs(const RetailLevelObject &vehicle) const { return words.names(script.moveToTarget, vehicle); }
    // OG-255: the issuer of this Player's object words (one per GameObjectManager object identity).
    RetailPlayerObjectWords &objectWords() { return words; }
    // OG-276: the +188 field as Character code reads it directly (`ldr [this, #0xbc]`, e.g. Character::goToVehicle
    // 0x2f2ed9): the stored word's Vehicle through RetailPlayerObjectHost::vehicleObject, without
    // PlayerTest::getVehicle 0x301231's cinematic gate. NULL for the empty word (vehicleObject is not asked).
    std::shared_ptr<RetailCharacterVehicle> vehicleField() {
        return car.vehicle ? host.vehicleObject(car.vehicle) : nullptr;
    }

    // OG-363: Character::getSkinMesh 0x2f1485 (`ldr r0, [r0, #0xac]`, LevelObject vt+0x5c of PlayerTest's Character
    // vtable) on the Player: Character +172, the AnimationInfo skinMesh word (GS3DStuff::FindAMesh of the context
    // scene, stored by Character::bindAnimation 0x2f23fd) that switchContext copies with +164..+176. It is the
    // attached binding's mesh (RetailActorAnimationBinding::meshInstance); NULL before the first switchContext
    // (Character(int) 0x2f3231 stores 0).
    RetailActorSceneNode *skinMeshNode() const;

    // ---- composed state
    RetailPlayer &carState() { return car; }
    RetailPlayerScriptState &scriptState() { return script; }       // +312 / +368
    RetailPlayerWeaponState &weaponState() { return weaponWords; }  // +0x1a0 / +0x1a4 / +0x1f8
    RetailWeaponState *currentWeapon();                              // WeaponManager::getCurrentWeapon
    void setObserver(RetailPlayerObserver value) { observer = std::move(value); }

    // ---- PlayerTest words (PlayerTest.h names; Character words are Character offsets)
    std::array<float, 3> cameraOffset{};    // Character +0x50 (get/setCameraOffset)
    // Character +0x44 / +0x48: setAnim's root bone X / Y. OG-643: names for the clock's one root cache, which
    // Character::updateAnimation 0x2f351c / 0x2f3526 reads and stores (they were a copy nothing read).
    float &root68 = movementState().animation.cachedRoot[0], &root72 = movementState().animation.cachedRoot[1];
    RetailActorFloorState floor;            // Character +0xa0 shadowBaseHeight
    float unknown308 = 0;                   // +308 camera-offset speed
    RetailPlayerObjectWord lastUsedVehicle;     // +316 (OG-255: an object word)
    RetailPlayerShop *closestShop = nullptr;    // +320
    std::int32_t attackState = 0;           // +328
    std::int32_t unknown332 = 0;            // +332 last frame time
    float unknown336 = 0;                   // +336 frame seconds
    float unknown340 = 0, unknown344 = 0, unknown348 = 0;
    bool unknown352 = false, lockRequested = false, targetLocked = false, lockUpdatePending = false;
    bool unknown357 = false, unknown359 = false;
    b2World *physicsWorld = nullptr;        // +360
    std::int32_t unknown364 = 0;
    std::array<bool, 4> movementKeys{};     // +378..+381
    bool damageDisabled = false, flag383 = false; // +382 / +383
    bool hitByCar384 = false;               // +384
    // OG-701, not an original word: the control lock that ContactListener::Add 0x320c64 took for the car that hit this
    // Player still waits for the end of his get-up clip 164 (switchCombatAnimation 0x2f517d). See releaseLostHitLock.
    bool hitLockHeld = false;
    std::uint32_t unknown388 = 0;           // +388 previous frame time
    float speed = 0;                        // +412
    bool unknown417 = false, unknown424 = false;
    std::array<std::int32_t, 2> contextArmor{};                  // +0x1fc
    std::array<std::shared_ptr<RetailActorScene>, 2> contextNodes; // +0x1b0 inactiveContextNodes
    std::array<RetailPlayerContextAnimation, 2> contextAnimations;
    std::array<std::int32_t, 4> contextRecord1{}; // +0x1c4.. (drift/jump/driven words, unknown440..)
    // OG-198: the driving statistics (PlayerTest(b2World*) 0x303834..0x303844 stores 0). Only
    // PlayerTest::addDistanceDriven 0x301855 / addCurrentDriftDistance 0x300e2d / driftFinished
    // 0x301821 / addCurrentJumpDistance 0x300e4d / jumpFinished 0x3017ed touch them (K10,
    // world_host_vehicle_world.h); units are the Vehicle's distance units, truncated per add.
    std::int32_t statDistanceDriven = 0; // +472 (+0x1d8)
    std::int32_t statDriftDistance = 0;  // +476 (+0x1dc)
    std::int32_t statJumpDistance = 0;   // +480 (+0x1e0)
    std::vector<RetailLevelObject *> photoTargets; // +0x1e4
    std::int32_t context() const { return contextWord; }

  private:
    struct CarHost;
    struct ControllerHost;
    struct MoveHost; // OG-643: retailPlayerMove's words and callees, answered by this Player
    friend struct CarHost;
    friend struct ControllerHost;
    friend struct MoveHost;
    void switchAnimCombatCase(std::int32_t animation);
    void releaseLostHitLock();
    void endLostCarInteraction();
    // OG-742: the scripted walk of a cinematic whose Player is being watched, and for how long he has stood still.
    struct WatchedWalk {
        bool on = false;
        RetailActorHeadingPoint destinationCm{};
        b2Vec2 anchor{0.f, 0.f}; // metres
        std::int32_t stillMs = 0;
    } watchedWalk;
    void passBlockingNpcs(bool cinematic, std::int32_t elapsedMs);
    void setPassesNpcs(bool);
    void releaseThrownDriver();
    void prepareContextScene(RetailActorScene &); // switchContext's new-scene preparation
    void note(std::string_view callee) {
        if (observer)
            observer(callee);
    }
    RetailActorScene &scene() const;
    RetailActorSceneNode &requireShadowNode() const;
    b2Body &body() const;
    std::shared_ptr<RetailLevelObject> targetObject() const;
    std::int32_t materialBuffer() const;

    RetailPlayerWorld &owners;
    RetailPlayerObjectHost &host;
    std::int32_t &contextWord;
    RetailPlayerScriptState script;
    RetailPlayer car;
    RetailPlayerWeaponState weaponWords;
    std::unique_ptr<CarHost> carHost;
    std::unique_ptr<ControllerHost> controllerHost;
    std::unique_ptr<RetailDirectPlayerController> controller;
    RetailPlayerObserver observer;
    RetailPlayerObjectWords words;
};

// World-load step 9 (GS3DStuff::load case 9, GS3DStuff.cpp:2286): new PlayerTest(s_world); the
// caller adds s_type[byte 40]; then WeaponManager::init, WeaponManager::setPlayer(player),
// minimap follow and switchContext(Context0, false). Returns the PlayerTest byte 40 (254).
// The Player is application-owned (the original never adds it to a GameObjectList).
std::uint8_t retailWorldLoadCreatePlayer(std::shared_ptr<RetailPlayerObject> &, RetailPlayerWorld &, b2World &);
