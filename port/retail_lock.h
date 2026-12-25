#pragma once

// OG-187: Lock.cpp of libsanangeles.so (the target-lock billboard singleton). See LOCK.md.
//
//   Lock::Lock(const char*, ISceneNode*, bool) 0x2fd079   -> RetailLock::RetailLock
//   Lock::getInstance() 0x2fd1cd                          -> RetailLockInstance::getInstance
//   Lock::setTarget(LevelObject*) 0x2fd205                -> RetailLock::setTarget
//   Lock::clean() 0x2fd055                                -> RetailLockInstance::clean
//   Lock::render() 0x2fd291 (OG-347)                      -> RetailLock::render
//
// Lock is 12 bytes: +0 the ITimer::getRealTime value of its construction (the health blink's cycle
// start, which render restarts), +4 the target LevelObject*, +8 the CustomBillboardSceneNode* built
// from "./sfx_lock.bdae". Lock::render is reached only from GS3DStuff::draw 0x2db999
// (`Lock::getInstance()->render()`, RetailLockInstance::render).

#include "retail_level_object.h"
#include "retail_scene_pool.h"

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>

class FileSystemBase;
class RetailActorGraph;
class RetailActorScene;
class RetailActorSceneNode;
class RetailColladaAnimatorDatabase;
class RetailCustomBillboard;

// Lock::getInstance's constructor argument (.rodata 0x41d8c0, 0x2fd1e6).
inline constexpr const char *retailLockSceneName = "./sfx_lock.bdae";

class RetailLockError : public std::logic_error {
  public:
    using std::logic_error::logic_error;
};

// The owners Lock reaches through Application::GetInstance()->device (+0x24); all borrowed, all
// outlive the Lock singleton.
struct RetailLockWorld {
    FileSystemBase &files;                    // CResFileManager (constructScene's resource load)
    RetailColladaAnimatorDatabase &animators; // the CGameBillboardFactory's constructScene(true) animator tail
    RetailActorGraph &graph;                  // device->getSceneManager() vt+0x24 -> getRootSceneNode() vt+0x94
    RetailScenePoolTimer &timer;              // device->getTimer() vt+0x38 -> ITimer::getRealTime() vt+0x8 (ctor, render)
    RetailLevelObjectTables &tables;          // LevelObject::s_type (setTarget's category read)
};

class RetailLock {
  public:
    // Lock(name, parent, flag) 0x2fd079. The parent and flag arguments are never read.
    //   +4 = NULL; device->getVideoDriver() (vt+0x18, result unused);
    //   smgr = device->getSceneManager(); a stack CGameBillboardFactory;
    //   +8 = constructScene(name, &factory) 0x297ddc, adjusted from its ISceneNode (+0x64);
    //   setLength(1000) 0x2f7a55; setChildrenMaterialType(node, 14) 0x2f7c71;
    //   setChildrenMaterialFlag(node, 0x80 / 0x100 / 0x200 / 0x2, false) 0x2f7ca9;
    //   smgr->getRootSceneNode()->addChild(node); billboard->drop();
    //   +0 = device->getTimer()->getRealTime(); ~CGameBillboardFactory.
    // `factory` is the CGameBillboardFactory composition (RetailLockInstance owns it, because the
    // native CustomBillboardSceneNode state lives in the factory, LOCK.md).
    RetailLock(const RetailLockWorld &, RetailGameBillboardFactory &factory, const std::string &name);
    RetailLock(const RetailLock &) = delete;
    RetailLock &operator=(const RetailLock &) = delete;
    // Lock has no destructor: Lock::clean's operator delete touches neither the target nor the
    // billboard, which stays a child of the scene root.
    ~RetailLock() = default;

    // setTarget 0x2fd205: +4 = target; NULL: billboard->setParent(NULL). Otherwise
    // s_type[target byte +0x24] == 3 (vehicle): setScale(2,2,2) and +0x20c = 100, else
    // setScale(1,1,1) and +0x20c = 0; then billboard->setParent(target +0x10 scene node).
    // A non-NULL target must be a canonical LevelObject owned by one std::shared_ptr.
    void setTarget(RetailLevelObject *);

    // render 0x2fd291 (LOCK.md "render"):
    //   +4 NULL: return.
    //   target->getHealth() (vt+0x50) <= 0: setTarget(NULL); billboard->setVisible(false) (the +0x64
    //     ISceneNode vt+0x50); billboard->render() (vt+0x24); return.
    //   now = device->getTimer()->getRealTime(); with 32-bit unsigned compares against +0 + 750 and
    //   +0 + 1000 (each sum wraps):
    //     now >= +0 + 750 and now < +0 + 1000: setColor(billboard, SColor(255, 255, 255, 255));
    //     else now < +0 + 1000: v = (u8)(int)((1.0f - (float)getHealth() / (float)getMaxHealth()) * 255.0f)
    //       (__aeabi_f2iz), setColor(billboard, SColor(255, 0, 255 - v, v)) (0xff000000 | ~v << 8 | v);
    //     else: +0 = device->getTimer()->getRealTime() (a second read);
    //   then billboard->setVisible(true), billboard->render().
    // CustomBillboardSceneNode::setColor 0x2f7ce9 is setRetailActorColor(root, colour, 0);
    // CustomBillboardSceneNode::render 0x2f7a21 is an empty `bx lr`, so it has no native statement.
    // An expired nonnull target throws (target()).
    void render();

    std::uint32_t time() const { return creationTime; } // +0
    // +4. A nonnull identity whose object is gone throws (the original reads a dangling word).
    RetailLevelObject *target() const;
    // The identity comparison `Lock::getInstance()->target == object`; an expired identity
    // designates no live object and compares false.
    bool targets(const RetailTargetEntity &) const;
    bool knownNull() const { return !targetIdentity; }
    // +8: the billboard scene (retained by the scene-root edge, not by Lock) and its
    // CustomBillboardSceneNode state. A billboard that left the graph throws.
    RetailActorScene &billboardScene() const;
    RetailCustomBillboard &billboard() const { return *billboardState; }
    // The ISceneNode the billboard's +0x1f8 parent word designates (NULL when none). Borrowed:
    // it is the root of the target's scene at the setTarget call.
    RetailActorSceneNode *parentNode() const { return parent; }

  private:
    void setBillboardParent(RetailActorSceneNode *, const std::shared_ptr<RetailActorScene> &life = nullptr);
    void setBillboardVisible(bool);
    RetailLevelObjectTables &tables;
    RetailScenePoolTimer &timer;
    std::uint32_t creationTime = 0;
    RetailLevelObject *targetIdentity = nullptr;
    std::weak_ptr<RetailLevelObject> targetLease;
    std::weak_ptr<RetailActorScene> scene;
    RetailCustomBillboard *billboardState = nullptr;
    RetailActorSceneNode *parent = nullptr;
};

// LevelObject vt+0x50 getHealth / vt+0x4c getMaxHealth over the native LevelObject classes. Only
// Character (getHealth 0x2f1475 / getMaxHealth 0x2f146d; NPC and PlayerTest keep them) and Vehicle
// (getHealth 0x307b69 +0x398 / getMaxHealth 0x307b61 +0x394) override the slots; every other
// LevelObject class keeps LevelObject::getHealth 0x2f74f1 / getMaxHealth 0x2f74ed (`movs r0, #0`). K19's RetailWorldNpcCombat::objectHealth reads vt+0x50 through
// retailLevelObjectHealth too.
std::int32_t retailLevelObjectHealth(RetailLevelObject &);
std::int32_t retailLevelObjectMaxHealth(RetailLevelObject &);

// Lock::s_lock (.bss 0x4b800c) and its two static functions, as ONE application-owned object.
// It is the production RetailLevelObjectLock (and so RetailPlayerTargetLock): every call resolves
// the current singleton through getInstance, as the original call sites do.
class RetailLockInstance final : public RetailLevelObjectLock {
  public:
    explicit RetailLockInstance(const RetailLockWorld &);
    ~RetailLockInstance() override;
    RetailLockInstance(const RetailLockInstance &) = delete;
    RetailLockInstance &operator=(const RetailLockInstance &) = delete;

    // getInstance 0x2fd1cd: when s_lock is NULL, s_lock = new Lock("./sfx_lock.bdae", NULL, true).
    RetailLock &getInstance();
    // clean 0x2fd055: when s_lock is set, operator delete(s_lock) and s_lock = NULL.
    void clean();
    RetailLock *current() const { return lock.get(); } // s_lock (no construction)

    // RetailPlayerTargetLock: Lock::getInstance()->setTarget(target) (PlayerTest::_SetTarget
    // 0x3012c8). The entity must be a canonical LevelObject.
    void setTarget(const std::shared_ptr<RetailTargetEntity> &) override;
    // RetailLevelObjectLock: Lock::getInstance()->target == object (LevelObject::disable).
    bool targets(const RetailTargetEntity &) override;
    // GS3DStuff::draw 0x2db999: Lock::getInstance() 0x2fd1cd, then render 0x2fd291.
    void render();
    // `Lock::getInstance()->billboard->activateAnimation()` (inlined in Character::shooted 0x2f6ba2 and
    // Vehicle::shooted 0x308eb6: byte +0x1fc = 1), what RetailCharacterHost::activateLockBillboard names.
    void activateBillboardAnimation();
    // The camera the billboard turns to in its OnAnimate; set before the first getInstance.
    void setBillboardCamera(std::function<RetailActorBillboardCamera()> camera) { factory.setCamera(std::move(camera)); }

  private:
    RetailLockWorld world;
    // The stack CGameBillboardFactory of every Lock construction. One native factory serves
    // them all: it holds the CustomBillboardSceneNode state of each billboard it built.
    RetailGameBillboardFactory factory;
    std::unique_ptr<RetailLock> lock;
};
