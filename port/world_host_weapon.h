#pragma once

// OG-210 (HOST_INVENTORY.md cluster K14): the production WeaponManager / Weapon object hosts, over
// the native owners. Every K14 row of the three interfaces is bound here (HOST_INVENTORY.md K14):
//
//   RetailWeaponHost (Weapon.cpp's callees outside Weapon / WeaponManager)
//     realTime                 device->getTimer()->getRealTime(): the session's device clock
//     launchRocket             Rocket::launch 0x330015: RetailRocketObject::launch
//     playBulletTrace          GS3DStuff::GetBulletManager 0x2dacd9 ->PlayBulletTrace 0x2f083d:
//                              the session host's RetailBulletTraceManager (NULL before step 12 throws)
//     muzzleOrigin             ISceneNode::getParent 0x272a91 ->getAbsolutePosition (vt+0xb8)
//     setVisible               ISceneNode::setVisible 0x27305d (vt+0x50)
//     addChild                 ISceneNode::addChild 0x273479 (vt+0x6c) under any parent, the global
//                              root or a node of a scene (OG-244 nested scene edges, SCENE_GRAPH.md):
//                              RetailActorGraph::addChild(parent, reference)
//     removeAll / remove       ISceneNode::removeAll 0x273b4d / remove 0x2728fd: RetailActorGraph's
//                              removeAll / remove of the same edges
//     updateAbsolutePosition   ISceneNode::updateAbsolutePosition 0x273141 (vt+0xd0)
//     drop                     IReferenceCounted::drop 0x1c5499 of a construction reference these
//                              hosts hold (constructFlash / constructSecondary)
//     sceneNodeFromUid         ISceneNode::getSceneNodeFromUID 0x273021 (RetailActorSceneNode::findUid)
//     firstTimeline            getAnimators 0x272915 ->first ->getTimelineCtrl (vt+0x44)
//     setLoop / jumpToStart / jumpToEnd / setFlashCallback  the CTimelineController (RetailTimeline)
//     constructFlash           CColladaDatabase::constructScene(name, true, &DefaultFactory) 0x297e45:
//                              one CResFileManager load per name, a DefaultFactory scene and, with the
//                              `true` (constructScene(bool) 0x297d8d), constructAnimator() const added
//                              to the root (vt+0x7c)
//     constructSecondary       CColladaDatabase::constructScene(name, CGameFactory) 0x297ddd: the
//                              session's CGameFactory scene, whose construction ran the 0x297d8d
//                              animator tail (RetailColladaSceneFactory, OG-246)
//     setMaterialFlag          GS3DStuff::SetMaterialFlag 0x2dc0ed (setRetailActorMaterialFlag)
//     addToRoot                getRootSceneNode()->addChild (RetailActorGraph::attachActor)
//     setPhotoTaken            CHudManager +0x74 byte +0x38 (Weapon::photo 0x330ef2): the K11
//                              RetailWorldHud's RetailHud::background photoTaken (OG-277)
//   RetailWeaponManagerHost (the PlayerTest / Character reads of WeaponManager.cpp)
//     playerFlags240 / playerVehicle / playerContextArmor / playerSceneNode / characterSceneNode
//                              GS3DStuff::playerTest (PlayerTest::GetPlayer 0x300dc9): Character +236,
//                              getVehicle (vt+0xbc, PlayerTest::getVehicle 0x301231), +0x1fc[context],
//                              LevelObject +16; setPlayer's Character is the session's Player
//   RetailPlayerWeaponHost (PlayerTest::switchWeapon 0x3016b5's callees)
//     characterSwitchWeapon    Character::switchWeapon 0x2f28ed (retailCharacterSwitchWeapon, ported
//                              here with Character::goFromCombatToIdle 0x2f27c9) on the Player
//     target / category        PlayerTest +0x108 (the Character target +264) / LevelObject::s_type[+36]
//     notifyTargeted           NPC::notifyTargeted(true, Player) 0x2fedad: the session's K03
//                              RetailWorldPlayerTargets (retailNpcNotifyTargeted)
//
// The other clusters' rows of these interfaces are the session's parts: K11 toggleWeaponSelector /
// hudSwitchWeapon (RetailWorldHud), K13 recordWeapon (RetailWorldAchievements), and K12 playSound
// through RetailWorldWeaponSound (SoundManager, unported). Character::ready 0x2f26ad on the Player
// runs over the K05 RetailPlayerCombatSource.
//
// Scene identities. A RetailWeaponNode is a LevelObject +16 identity (a RetailActorScene, whose
// ISceneNode is its root), a scene these hosts constructed, or a RetailActorSceneNode found below
// one of them by getSceneNodeFromUID. Every call resolves the identity against the live owners (the
// scenes these hosts hold, the global root's actor children, the WeaponManager's Weapons); an
// identity no live owner knows throws. OG-685: WeaponManager::setWeapon 0x331821's removeAll takes the
// gun in the hand out of the hierarchy. The gun lives on: LevelObject::Load 0x316fed never drops the
// constructScene reference, ~LevelObject 0x3172e5 does. So the Weapon is asked for a scene without a parent.
// A RetailWeaponTimeline is the RetailTimeline of a node's first animator (firstTimeline).
//
// Precise blockers (they throw, naming the unported owner; WEAPON.md "OG-210"):
//   * Moving or dropping an AUTHORED scene node (addChild of a getSceneNodeFromUID node, removeAll /
//     remove of an authored child): its scene's vectors own it (SCENE_GRAPH.md). Whole scenes (a
//     construction of these hosts, or a scene an edge holds) move under any parent.
//   * getAnimators of a node whose first animator (RetailActorSceneNode::firstAnimator) is not a
//     RetailColladaAnimator (no native getTimelineCtrl).

#include "retail_character.h"
#include "retail_weapon_manager.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

class FileSystemBase;
class RetailActorGraph;
class RetailActorGraphReference;
class RetailActorLoadedResource;
class RetailActorScene;
class RetailActorSceneNode;
class RetailBulletTraceManager;
class RetailColladaAnimator;
class RetailColladaAnimatorDatabase;
class RetailPlayerCombatSource;
class RetailPlayerObject;
class RetailPlayerTargetHost;
class RetailScenePoolTimer;
class RetailTimeline;
class RetailWorldAchievements;
class RetailWorldHud;
struct RetailLevelObjectTables;

// ---------------------------------------------------------------- Character::switchWeapon
// The Character as Character::switchWeapon 0x2f28ed and goFromCombatToIdle 0x2f27c9 reach it.
class RetailCharacterWeaponSwitch {
  public:
    virtual ~RetailCharacterWeaponSwitch() = default;
    virtual std::int32_t currentAnimation() = 0; // Character +124 (isCurrentAnimation 0x2f156d)
    virtual std::uint32_t &flags240() = 0;       // Character +236 movementFlags
    // vt+0xa0 setAnimation(id, speed, loop, rootMotion, directional).
    virtual void setAnimation(std::int32_t id, float speed, bool loop, bool rootMotion, bool directional) = 0;
    virtual std::int32_t specificAnimation(std::int32_t request) = 0; // getSpecificAnimation 0x2f1a31
    virtual RetailWeapon *weapon() = 0;                              // vt+0xd8 getWeapon
    virtual void ready(float speed) = 0;                             // Character::ready 0x2f26ad
    virtual void goToIdle() = 0;                                     // Character::goToIdle 0x2f1cfd
};
// Character::goFromCombatToIdle 0x2f27c9: flags240 &= 0xf3ffffff; then by the current animation
// 0x32 -> 0x36, 0x37 -> 0x3a, 0x3b -> 0x3f, 0x40 -> (getWeapon()->getWeaponType() == 7 ? 0x42 : 0x47),
// 0x49 -> 0x50, 0x59 -> 0x60 (setAnimation(id, 1.0f, false, false, false), then return); any other
// animation: setAnimation(getSpecificAnimation(0xa5), 1.0f, false, false, false), then, with flags240
// bit 22, ready(1.0f) and flags240 &= ~0x400000. A NULL weapon is the original NULL dereference.
void retailCharacterGoFromCombatToIdle(RetailCharacterWeaponSwitch &);
// Character::switchWeapon 0x2f28ed: a current animation among the twenty combat animations (0x59,
// 0x32, 0x37, 0x3b, 0x49, 0x40, 0x60, 0x36, 0x3a, 0x3f, 0x50, 0x47, 0x42, 0x8f, 0x8c, 0x8d, 0x8e, 0x92,
// 0x91, 0x8a, tested in that order): flags240 |= 0x400000, goFromCombatToIdle; otherwise goToIdle
// when (flags240 & 0xfe) == 0.
void retailCharacterSwitchWeapon(RetailCharacterWeaponSwitch &);
// The native Player as Character::switchWeapon / goFromCombatToIdle reach it: its Character fields
// and calls; ready is the Player's combat view (K05). Shared by K14 (PlayerTest::switchWeapon) and
// K25 (CControlManager's goFromCombatToIdle, world_host_controls_foot.cpp).
class RetailPlayerWeaponSwitch final : public RetailCharacterWeaponSwitch {
  public:
    RetailPlayerWeaponSwitch(RetailPlayerObject &player, RetailPlayerCombatSource &combat)
        : player(player), combat(combat) {}
    std::int32_t currentAnimation() override;
    std::uint32_t &flags240() override;
    void setAnimation(std::int32_t id, float speed, bool loop, bool rootMotion, bool directional) override;
    std::int32_t specificAnimation(std::int32_t request) override;
    RetailWeapon *weapon() override;
    void ready(float speed) override;
    void goToIdle() override;

  private:
    RetailPlayerObject &player;
    RetailPlayerCombatSource &combat;
};

// ---------------------------------------------------------------- dependencies
// SoundManager as Weapon.cpp reaches it (K12, unported): SoundManager +0x8c = true;
// playEx(id, 0, false, 1.0f, 0, true, 1.0f, 0) 0x352b69; +0x8c = false.
class RetailWorldWeaponSound {
  public:
    virtual ~RetailWorldWeaponSound() = default;
    virtual void playWeaponSound(std::int32_t id) = 0;
};

// The owners the K14 hosts borrow; all outlive them. The session parts that exist only later (the
// K11 / K13 parts, the step-9 Player and its K03 targets, the step-12 bullet manager) are resolved
// at each call.
struct RetailWorldWeaponOwners {
    FileSystemBase &files;                    // CResFileManager (constructFlash)
    RetailActorGraph &graph;                  // the scene manager's root
    RetailColladaAnimatorDatabase &animators; // constructScene(bool) 0x297d8d's constructAnimator() const
    RetailLevelObjectFactory &gameFactory;    // CGameFactory::getInstance 0x2db9a9 (constructSecondary)
    RetailScenePoolTimer &timer;              // Application::GetDevice()->getTimer()
    RetailLevelObjectTables &tables;          // LevelObject::s_type
    RetailWorldWeaponSound &sound;            // K12 SoundManager
    RetailPlayerCombatSource &playerCombat;   // K05: the Player's combat view (Character::ready)
    std::function<RetailWorldHud &()> hud;                    // K11 CHudManager (the session's)
    std::function<RetailWorldAchievements &()> achievements;  // K13 AchievementManager (the session's)
    std::function<RetailBulletTraceManager *()> bulletManager; // GS3DStuff::s_bulletManager (step 12)
    std::function<RetailPlayerObject *()> player;              // GS3DStuff::playerTest (step 9)
    std::function<RetailPlayerTargetHost *()> playerTargets;   // K03 RetailWorldPlayerTargets (step 9)
    // OG-685: Application +0x50 WeaponManager, whose Weapons hold their scenes while those have no parent.
    std::function<RetailWeaponManager *()> weaponManager;
};

// ---------------------------------------------------------------- RetailWeaponHost
class RetailWorldWeaponHost final : public RetailWeaponHost {
  public:
    explicit RetailWorldWeaponHost(const RetailWorldWeaponOwners &);
    ~RetailWorldWeaponHost() override;
    RetailWorldWeaponHost(const RetailWorldWeaponHost &) = delete;
    RetailWorldWeaponHost &operator=(const RetailWorldWeaponHost &) = delete;

    std::uint32_t realTime() override;
    void playSound(std::int32_t id) override;                     // K12
    void recordWeapon(std::int32_t type, bool locked) override;   // K13
    void toggleWeaponSelector(bool show) override;                // K11
    void launchRocket(RetailLevelObject *rocket, const RetailWeaponPoint &direction) override;
    void playBulletTrace(const RetailWeaponPoint &start, const RetailWeaponPoint &target, bool flag,
                         const RetailWeaponPoint &impact) override;
    RetailWeaponPoint muzzleOrigin(RetailWeaponNode muzzle) override;
    void setPhotoTaken() override;
    void setVisible(RetailWeaponNode, bool) override;
    void addChild(RetailWeaponNode parent, RetailWeaponNode child) override;
    void removeAll(RetailWeaponNode) override;
    void remove(RetailWeaponNode) override;
    void updateAbsolutePosition(RetailWeaponNode, bool) override;
    void drop(RetailWeaponNode) override;
    RetailWeaponNode sceneNodeFromUid(RetailWeaponNode, std::string_view uid) override;
    std::optional<RetailWeaponTimeline> firstTimeline(RetailWeaponNode) override;
    void setLoop(RetailWeaponTimeline, bool) override;
    void jumpToStart(RetailWeaponTimeline) override;
    void jumpToEnd(RetailWeaponTimeline) override;
    void setFlashCallback(RetailWeaponTimeline, RetailWeaponNode) override;
    RetailWeaponNode constructFlash(const std::string &name) override;
    RetailWeaponNode constructSecondary(const std::string &name) override;
    void setMaterialFlag(RetailWeaponNode, std::uint32_t flag, bool) override;
    void addToRoot(RetailWeaponNode) override;

    // ---- native views
    // The live ISceneNode of an identity (a scene's root, or a node below it); NULL for one no live
    // owner knows.
    RetailActorSceneNode *liveNode(RetailWeaponNode) const;
    // The scene these hosts constructed for `node` while it lives (NULL otherwise), and the
    // construction references (constructFlash / constructSecondary) they still hold on it.
    std::shared_ptr<RetailActorScene> constructedScene(RetailWeaponNode) const;
    std::int32_t heldReferences(RetailWeaponNode) const;
    RetailTimeline *liveTimeline(RetailWeaponTimeline) const;

  private:
    struct Constructed {
        std::weak_ptr<RetailActorScene> scene;
        std::shared_ptr<RetailActorScene> held; // the construction references (`references` of them)
        std::int32_t references = 0;
    };
    struct Resolved {
        RetailActorScene *scene = nullptr; // the owning scene
        RetailActorSceneNode *node = nullptr;
    };
    // The reference a listed Weapon holds on its LevelObject +16 scene (RetailLevelObject::constructedScene).
    std::shared_ptr<RetailActorScene> weaponScene(const void *identity) const;
    RetailActorScene *liveScene(const void *identity) const;
    Resolved resolve(const void *identity) const;
    RetailActorSceneNode &node(RetailWeaponNode, const char *call);
    RetailTimeline &timeline(RetailWeaponTimeline, const char *call);
    RetailActorGraphReference reference(RetailWeaponNode, const char *call);
    RetailWeaponNode adopt(std::shared_ptr<RetailActorScene>);

    RetailWorldWeaponOwners o;
    std::map<const void *, Constructed> scenes;
    std::map<const void *, const void *> nodes;     // a getSceneNodeFromUID node -> its scene's identity
    std::map<const void *, std::weak_ptr<RetailTimeline>> timelines;
    std::map<std::string, std::shared_ptr<RetailActorLoadedResource>> resources; // CResFileManager loads
};

// ---------------------------------------------------------------- RetailWeaponManagerHost
class RetailWorldWeaponManagerHost final : public RetailWeaponManagerHost {
  public:
    explicit RetailWorldWeaponManagerHost(const RetailWorldWeaponOwners &);
    void toggleWeaponSelector(bool show) override; // K11
    std::uint32_t playerFlags240() override;
    bool playerVehicle() override;
    std::int32_t playerContextArmor(std::int32_t context) override;
    RetailWeaponNode playerSceneNode() override;
    RetailWeaponNode characterSceneNode(const void *character) override;

  private:
    RetailPlayerObject &player(const char *call);
    RetailWorldWeaponOwners o;
};

// ---------------------------------------------------------------- RetailPlayerWeaponHost
class RetailWorldPlayerWeaponHost final : public RetailPlayerWeaponHost {
  public:
    explicit RetailWorldPlayerWeaponHost(const RetailWorldWeaponOwners &);
    void hudSwitchWeapon() override;               // K11
    void hudSwitchWeapon(std::int32_t id) override; // K11
    void characterSwitchWeapon() override;
    RetailLevelObject *target() override;
    std::int32_t category(RetailLevelObject *) override;
    void notifyTargeted(RetailLevelObject *npc) override;

  private:
    RetailPlayerObject &player(const char *call);
    RetailWorldWeaponOwners o;
};
