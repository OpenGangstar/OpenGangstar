#pragma once

// Weapon effects (OG-143): Rocket.cpp (Rocket(int) 0x32fd91, launch 0x330015,
// Update 0x32fde9, explode 0x32fbd5), Explosion.cpp (drawExplosion 0x32f8c1's
// body, applyExplosionDamage 0x32f769) and BulletTraceManager.cpp
// (BulletTraceManager() 0x2f0f89 state, PlayBulletTrace 0x2f083d, OnAnimate
// 0x2f064d, render 0x2f09c5) of libsanangeles.so. The rocket body is a real
// Box2D body in the native b2World. Scene, sound, PhysicAttributes and object
// operations are required interfaces naming their original addresses; none
// has a default. See COMBAT.md.

#include "retail_actor_heading.h"
#include "retail_billboard.h"
#include "retail_physics.h"
#include "retail_scene.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

class RetailLevelObject;
using RetailEffectPoint = std::array<float, 3>;
using RetailEffectObject = RetailLevelObject *; // LevelObject identity (NULL allowed)

class RetailWeaponEffectError : public std::logic_error {
  public:
    using std::logic_error::logic_error;
};

// ---- Explosion ------------------------------------------------------------

// Explosion::s_explosion and s_cameraShakeTimer (ONE per application).
struct RetailExplosionGlobals {
    void *explosion = nullptr;     // s_explosion (loadExplosion's scene)
    float cameraShakeTimer = 0.f;  // s_cameraShakeTimer
};

class RetailExplosionHost {
  public:
    virtual ~RetailExplosionHost() = default;
    // b2World::Query(bounds, shapes, 100) over PhysicAttributes::s_world: for
    // each returned shape in order, the owner LevelObject of its body's
    // PhysicsBodyData, or NULL for no data / no owner.
    virtual std::vector<RetailEffectObject> queryOwners(float lowerX, float lowerY, float upperX, float upperY) = 0;
    virtual RetailEffectPoint objectPosition(RetailEffectObject) = 0;       // vt+0x30 GetPosition
    virtual void objectApplyDamage(RetailEffectObject, std::int32_t amount, RetailEffectObject source,
                                   bool flag) = 0;                          // vt+0x84 applyDamage
    virtual std::int32_t objectCategory(RetailEffectObject) = 0;            // LevelObject::s_type[objectType]
    virtual std::uint32_t objectFlags240(RetailEffectObject) = 0;           // Character+236
    virtual std::int32_t objectHealth(RetailEffectObject) = 0;              // vt+0x50 getHealth
    virtual std::uint32_t objectFlags4(RetailEffectObject) = 0;             // LevelObject+4 (ldr)
    virtual void storeObjectFlags4(RetailEffectObject, std::uint32_t) = 0;  // LevelObject+4 (str)
    virtual void *objectSceneNode(RetailEffectObject) = 0;                  // LevelObject+16
    virtual void *objectShadowNode(RetailEffectObject) = 0;                 // Character+176
    virtual bool objectIsPlayer(RetailEffectObject) = 0;                    // Character::isPlayer0x2f1999
    virtual RetailEffectObject lockTarget() = 0;                            // Lock::getInstance()->target
    virtual void lockClearTarget() = 0;                                     // Lock::setTarget(0)
    virtual void setNodeVisible(void *node, bool) = 0;
    // ---- drawExplosion: loadExplosion0x32f... (constructScene of
    // "./p_explosion_00.bdae", material setup, hidden under the root) stays a
    // required producer; it records its node in RetailExplosionGlobals.
    virtual void loadExplosion(RetailExplosionGlobals &) = 0;
    virtual void setNodePosition(void *node, const RetailEffectPoint &) = 0;
    virtual void updateNodeAbsolutePosition(void *node, bool) = 0;
    virtual void setMaterialFlag(void *node, std::uint32_t flag, bool value) = 0; // GS3DStuff::SetMaterialFlag
    // First animator's getTimelineCtrl(); when present: setLoop(false),
    // jumpTo(startTime), callback = ExplosionAnimCallback, callbackData = node.
    virtual bool restartExplosionTimeline(void *node) = 0;
};

// Production queryOwners: the real b2World::Query over the AABB (at most 100
// shapes, in Box2D's order); each shape's body user data is the native
// RetailPhysicsBodyData, whose owner identity `owner` maps to its LevelObject
// (NULL data or NULL owner give NULL, which applyExplosionDamage skips).
std::vector<RetailEffectObject> retailExplosionQueryOwners(
    b2World &, float lowerX, float lowerY, float upperX, float upperY,
    const std::function<RetailEffectObject(const RetailPhysicsOwnerState &)> &owner);

// Explosion::drawExplosion(position, scale): the scale is unused.
void retailDrawExplosion(RetailExplosionGlobals &, RetailExplosionHost &, const RetailEffectPoint &position);
// Explosion::applyExplosionDamage0x32f769 (static).
void retailApplyExplosionDamage(RetailExplosionHost &, RetailEffectObject source, const RetailEffectPoint &position,
                                float radius, std::int32_t damage);

// ---- Rocket ---------------------------------------------------------------

// The Structs::Rocket (Read 0x315355, RetailRocketRecord) words that
// Rocket::Load0x32fb19 copies into Rocket+64..+84.
struct RetailRocketRecord;
struct RetailRocketValues {
    static RetailRocketValues fromRecord(const RetailRocketRecord &); // Load's copy order
    std::int32_t damage = 0;          // record +76 -> Rocket+64
    std::int32_t radius = 0;          // record +80 -> Rocket+68 (explosion radius)
    std::int32_t speed = 0;           // record +92 -> Rocket+72
    std::int32_t bodyRadius = 0;      // record +84 -> Rocket+76
    std::int32_t explosionScale = 0;  // record +72 -> Rocket+80
    std::int32_t launchDuration = 0;  // record +88 -> Rocket+84
};

// The Rocket LevelObject, its scene node, PhysicAttributes and owner.
class RetailRocketHost {
  public:
    virtual ~RetailRocketHost() = default;
    virtual RetailEffectObject rocketObject() = 0;               // this Rocket as LevelObject
    virtual RetailEffectPoint rocketPosition() = 0;              // vt+0x30 LevelObject::GetPosition0x31684d
    virtual void rocketSetPosition(const RetailEffectPoint &) = 0; // vt+0x40 LevelObject::SetPosition
    virtual RetailEffectPoint rocketRight() = 0;                 // vt+0x38 LevelObject::GetRight0x317855
    virtual std::uint32_t &rocketFlags4() = 0;                   // LevelObject+4
    // sceneNode (+16): absolute transformation copy, root addChild, then
    // setRelativeTransformation(copy) (launch keeps the world placement).
    virtual void reparentToRootKeepingTransform() = 0;
    virtual void setRotation(const RetailActorHeadingQuaternion &) = 0; // sceneNode setRotation
    virtual void updateAbsolutePosition(bool) = 0;
    virtual void setVisible(bool) = 0;
    // PhysicAttributes (+24).
    virtual void copyOwnerPhysicInfo() = 0;          // SetPhysicInfo(*owner->+24->info, 0)
    virtual std::int32_t physicsIndex() = 0;         // PhysicAttributes::getIndex
    virtual void setIsOnGround(std::int32_t slot, bool) = 0; // PhysicAttributes::SetIsOnGround
    virtual float groundHeight(const RetailEffectPoint &) = 0; // PhysicAttributes::GetHeight0x31ff49(p, 0, false)
    // `new PhysicsBodyData(this, GS3DStuff::FindAMesh(sceneNode))`: the record
    // the host owns for the body (RetailPhysicsBodyData), stored as user data.
    virtual RetailPhysicsBodyData *rocketBodyData() = 0;
    virtual void gomAdd() = 0;                       // GameObjectManager::Add(this, 0)
    virtual void ownerRocketLaunched() = 0;          // Character::onRocketLaunched(owner)
    virtual void playSound(std::int32_t id) = 0;     // SoundManager playEx bracketed by +140
};

class RetailRocket {
  public:
    // Rocket(int)0x32fd91: body/weapon NULL, owner GetPlayer, +88 0, +92 and
    // launched false, then Explosion::loadExplosion. The record is Load's copy.
    RetailRocket(b2World &, RetailRocketHost &, RetailExplosionGlobals &, RetailExplosionHost &, RetailRocketValues);
    // ~Rocket D2 0x32fd15: beginDestruction, for a Rocket nobody began. A failure
    // there ends the process with its reason (retailTeardownAbort).
    ~RetailRocket();
    // OG-665: the body of ~Rocket D2 0x32fd15: user data released, DestroyBody,
    // PhysicAttributes (host-owned, freed after it), then onRocketLaunched when
    // still launched (0x32fd76). The host may throw there, so an owner that can
    // report an error calls this first, once, before it destroys the Rocket.
    void beginDestruction();
    bool destructionBegun() const { return begun; }
    RetailRocket(const RetailRocket &) = delete;
    RetailRocket &operator=(const RetailRocket &) = delete;

    // OG-156: Rocket::Load0x32fb19's copy into +64..+84 when the RetailRocket is constructed
    // by Rocket(int) before Load (RetailRocketObject), instead of with the values.
    void load(const RetailRocketValues &record) { values = record; }

    void launch(RetailEffectPoint direction);   // 0x330015
    void update(std::int32_t elapsed);          // vt+0x6c 0x32fde9
    void explode(bool drawEffect);              // 0x32fbd5

    b2Body *body() const { return rocketBody; }
    bool launched() const { return isLaunched; }
    bool explodedPending() const { return exploded92; }
    std::int32_t launchTimer() const { return timer88; }
    const RetailEffectPoint &direction() const { return direction96; }
    const RetailEffectPoint &launchPosition() const { return start108; }
    const RetailRocketValues &record() const { return values; }

  private:
    b2World &world;
    RetailRocketHost &host;
    RetailExplosionGlobals &explosion;
    RetailExplosionHost &explosionHost;
    RetailRocketValues values;
    b2Body *rocketBody = nullptr;   // +52
    std::int32_t timer88 = 0;       // +88
    bool exploded92 = false;        // +92
    bool isLaunched = false;        // +93
    bool begun = false;             // beginDestruction ran (port state)
    RetailEffectPoint direction96{}, start108{};
};

// ---- BulletTraceManager ----------------------------------------------------

struct RetailBulletTrace {
    RetailEffectPoint start{}, target{}, impactNormal{}; // record +0 / +12 / +24
    bool showImpact = false;                              // +36
    float current = 0.f, progress = 0.f, rate = 0.f;      // +40 / +44 / +48
};
struct RetailBulletTraceVertex { // S3DVertex: position, normal, SColor, (u, v)
    RetailEffectPoint position{}, normal{};
    std::uint32_t color = 0;     // ARGB
    float u = 0.f, v = 0.f;
};

class RetailBulletTraceHost {
  public:
    virtual ~RetailBulletTraceHost() = default;
    virtual std::int32_t traceRand48() = 0;       // lrand48
    // Impact node i ("./beretta_flash.bdae" scenes the ctor builds).
    virtual void impactSetVisible(std::size_t i, bool) = 0;
    virtual void impactSetPosition(std::size_t i, const RetailEffectPoint &) = 0;
    virtual void impactSetRotation(std::size_t i, const RetailActorHeadingQuaternion &) = 0;
    virtual void impactUpdateAbsolutePosition(std::size_t i, bool) = 0;
    // First animator's getTimelineCtrl(); when present: setLoop(false),
    // jumpTo(startTime), callback = WepaonAnimCallback, callbackData = node.
    virtual bool impactRestartTimeline(std::size_t i) = 0;
    // render: active camera absolute position, setMaterial(material),
    // setTransform(ETS_WORLD, identity), then drawVertexPrimitiveList(vertices,
    // indices, 0, vertexCount, primitiveCount, EVT_STANDARD, EPT_TRIANGLES, EIT_16BIT, 0).
    virtual RetailEffectPoint cameraAbsolutePosition() = 0;
    virtual void setMaterialAndIdentity() = 0;
    virtual void drawTriangles(const std::array<RetailBulletTraceVertex, 24> &, const std::array<std::uint16_t, 24> &,
                               std::uint32_t vertexCount, std::uint32_t primitiveCount) = 0;
};

// BulletTraceManager's own ISceneNode side, as OnRegisterSceneNode 0x2f035d reaches it.
class RetailBulletTraceSceneNode {
  public:
    virtual ~RetailBulletTraceSceneNode() = default;
    // The node's +0x120 word (E_CULLING_TYPE: EAC_OFF 0, EAC_BOX 1, EAC_FRUSTUM_BOX 2).
    virtual std::int32_t automaticCulling() = 0;            // ISceneNode::getAutomaticCulling 0x272a39
    virtual void setAutomaticCulling(std::int32_t) = 0;     // ISceneNode::setAutomaticCulling 0x272a31
    // sceneManager (+0x118) vt+0xbc: CSceneManager::registerNodeForRendering 0x2196fd (this, material,
    // data, pass); the returned unsigned int is not read.
    virtual void registerNodeForRendering(const void *material, const void *data, std::int32_t pass) = 0;
};

class RetailBulletTraceManager {
  public:
    // BulletTraceManager()0x2f0f89 state: activeTraces 0, indices 0..23,
    // vertex colours 0xffaaaaaa (gray) / 0xff007777 (every third, green).
    // The material and the eight impact scenes are the host's.
    explicit RetailBulletTraceManager(RetailBulletTraceHost &);
    void playBulletTrace(const RetailEffectPoint &start, const RetailEffectPoint &target, bool flag,
                         const RetailEffectPoint &impact); // 0x2f083d
    void onAnimate();                                       // 0x2f064d (the time argument is unused)
    void render();                                          // 0x2f09c5
    // 0x2f035d: when activeTraces (+744) > 0 (signed), save the node's AutomaticCulling, set
    // EAC_OFF, registerNodeForRendering(this, NULL, NULL, pass 6), restore the saved culling.
    // No ISceneNode::OnRegisterSceneNode base call (no children).
    void onRegisterSceneNode(RetailBulletTraceSceneNode &node) const;

    std::int32_t active() const { return activeTraces; }
    const std::array<RetailBulletTrace, 8> &traces() const { return records; }
    const std::array<RetailBulletTraceVertex, 24> &vertices() const { return vertexArray; }

  private:
    RetailBulletTraceHost &host;
    std::array<RetailBulletTrace, 8> records{};
    std::int32_t activeTraces = 0;
    std::array<std::uint16_t, 24> indices{};
    std::array<RetailBulletTraceVertex, 24> vertexArray{};
};

// ---- BulletTraceManager's scenes and driver calls (OG-431: one body for both renderers) ------------------------------
// OG-431 moved these here from world_host_boundary.h, so that the switch-on session boundary and the switch-off
// CityRender (city_combat_draw.h) run the same BulletTraceManager scene and driver statements.

// BulletTraceManager() 0x2f0f89's SMaterial (+0x2ec): setFlag(2, false), setFlag(256, false),
// setType(13) (0x2f1068: a changed type dirties +0x344 bit 0), setFlag(512, false), setFlag(1024, false). The ctor
// sets no texture (layer 0 stays NULL).
RetailBillboardMaterial retailBulletTraceMaterial();
inline constexpr const char *retailBulletImpactPath = "./beretta_flash.bdae";
inline constexpr std::size_t retailBulletImpactCount = 8;

// WepaonAnimCallback 0x3302fd (callbackData = the scene node): setVisible(false) (vt+0x50, 0x330308).
class RetailTimeline;
void retailWepaonAnimCallback(RetailTimeline &, void *node);

// BulletTraceManager::render 0x2f09c5's driver calls, recorded for the renderer: setMaterial(
// material), setTransform(ETS_WORLD, identity), drawVertexPrimitiveList(vertices, indices, 0,
// vertexCount, primitiveCount, EVT_STANDARD, EPT_TRIANGLES, EIT_16BIT, 0).
struct RetailBulletTraceDraw {
    RetailBillboardMaterial material;
    RetailSceneMatrix world = retailSceneIdentity;
    std::array<RetailBulletTraceVertex, 24> vertices{};
    std::array<std::uint16_t, 24> indices{};
    std::uint32_t vertexCount = 0, primitiveCount = 0;
};

class RetailActorScene;
class RetailActorLoadedResource;
class RetailColladaAnimatorDatabase;
// CColladaDatabase::constructScene(name, true, &DefaultFactory) 0x297e45 over the one CResFileManager `resource` of
// `name`: constructScene() const 0x296dc1 (a fresh DefaultFactory scene), then constructScene(bool) 0x297d8d's
// animator tail on `animators` (OG-235). OG-431: the one construction of the weapon effect scenes, the muzzle flash
// (Weapon::loadWeaponFlash 0x3305c9: the session's RetailWorldWeaponHost::constructFlash and CityRender's) and the
// bullet impacts below.
std::shared_ptr<RetailActorScene> retailConstructDefaultFactoryScene(const std::shared_ptr<RetailActorLoadedResource> &resource,
                                                                     RetailColladaAnimatorDatabase &animators,
                                                                     const std::string &name);
// One BulletTraceManager() 0x2f0f89 impact (0x2f1154..0x2f118c): CColladaDatabase::constructScene(
// "./beretta_flash.bdae", true, &DefaultFactory) 0x297e45 over the one loaded `resource` (constructScene() const
// 0x296dc1, then constructScene(bool) 0x297d8d's animator tail on `animators`), then setVisible(false) (vt+0x50).
// The root addChild is the caller's (the session's RetailActorGraph; CityRender draws its scenes itself).
std::shared_ptr<RetailActorScene> retailConstructBulletImpact(const std::shared_ptr<RetailActorLoadedResource> &resource,
                                                              RetailColladaAnimatorDatabase &animators);

// The RetailBulletTraceHost body over RetailActorScene impacts and a recorded driver: OnAnimate 0x2f064d's impact calls
// (vt+0x50 setVisible, vt+0x34 setPosition, vt+0x38 setRotation, vt+0xd0 updateAbsolutePosition and the timeline
// restart 0x2f07de) and render 0x2f09c5's setMaterial / setTransform / drawVertexPrimitiveList. The session boundary
// (world_host_boundary.cpp) and CityRender (city_combat_draw.cpp) derive from it; there is no second body.
class RetailBulletTraceSceneHost : public RetailBulletTraceHost {
  public:
    void impactSetVisible(std::size_t i, bool) override;
    void impactSetPosition(std::size_t i, const RetailEffectPoint &) override;
    void impactSetRotation(std::size_t i, const RetailActorHeadingQuaternion &) override;
    void impactUpdateAbsolutePosition(std::size_t i, bool recursive) override;
    // 0x2f07de: getAnimators()->first (no empty-list test: an impact without an animator throws, the original reads
    // the empty list's head) ->getTimelineCtrl (vt+0x44); a NULL controller ends; otherwise setLoop(false) (vt+0x40),
    // jumpTo(+0x10) (vt+0xc), +8 = WepaonAnimCallback, +0xc = impacts[i].
    bool impactRestartTimeline(std::size_t i) override;
    // setMaterial(+0x2ec) (vt+0x44) and setTransform(ETS_WORLD, matrix4()) (vt+0x3c).
    void setMaterialAndIdentity() override;
    void drawTriangles(const std::array<RetailBulletTraceVertex, 24> &, const std::array<std::uint16_t, 24> &,
                       std::uint32_t vertexCount, std::uint32_t primitiveCount) override;

  protected:
    virtual RetailActorScene &bulletImpact(std::size_t i) = 0;            // impacts[i] (+0x0c..)
    virtual const RetailBillboardMaterial &bulletTraceMaterial() = 0;     // the ctor's SMaterial (+0x2ec)
    virtual std::optional<RetailBillboardMaterial> &driverMaterial() = 0; // the driver's current SMaterial
    virtual void recordBulletTraceDraw(const RetailBulletTraceDraw &) = 0; // drawVertexPrimitiveList (vt+0xa8)
};
