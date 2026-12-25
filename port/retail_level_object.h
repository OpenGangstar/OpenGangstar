#pragma once

#include "metatype_loader.h"
#include "retail_character_target.h"
#include "retail_game_object_list.h"
#include "retail_scene.h"
#include "retail_scene_pool.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

class RetailActorGraph;
class RetailActorScene;
class RetailLevelObject;
class RetailMiniMap;

// ScriptManager::displayOnMinimap(LevelObject*, bool, bool) 0x33e975 (OG-192; defined in
// retail_level_object_kinds.cpp over retailDisplayOnMinimap): visible: return when flags4 & 0x20,
// else MiniMap::registerForMapTracking(object, animate) when there is a MiniMap, then flags4 |= 0x20;
// hidden: flags4 &= ~0x20, then MiniMap::deregisterForMapTracking(object) when there is one. The
// MiniMap is Application +0x4c (CHudManager) +0x88, possibly null.
void retailScriptManagerDisplayOnMinimap(RetailMiniMap *minimap, RetailLevelObject &object, bool visible,
                                         bool animate);

// Original LevelObject::s_type / s_nodePoolID / s_nodePoolMinimumSize. ONE
// world-owned instance borrowed by every LevelObject; no per-object copy.
// Default construction is the retail .data image (only [0] initialized);
// setup0x3167e1 is the exact reset every level load requires first.
struct RetailLevelObjectTables {
    static constexpr std::uint8_t noPool = 255;
    std::array<std::int32_t, 256> category{}; // s_type, -1 = unset.
    std::array<std::uint8_t, 256> poolId{};   // s_nodePoolID, 255 = none.
    std::array<std::uint8_t, 256> minimum{};  // s_nodePoolMinimumSize.
    RetailLevelObjectTables();
    void setup();
};

// Original CColladaDatabase scene construction with the Load factory. The pool
// path reuses the inherited constructScene0x297ddc boundary (which the pool
// requires to be nonnull). Load itself stores whatever construction returns:
// NULL is the original "no scene" outcome, never a fabricated scene.
class RetailLevelObjectFactory : public RetailScenePoolFactory {
  public:
    // Original CColladaDatabase::constructNode(scene, node, factory)0x2971c9.
    // Returns the sole construction reference, or null exactly where the
    // original returns NULL.
    virtual std::shared_ptr<RetailActorScene> constructNode(const std::string &scene,
                                                            const std::string &node) = 0;
};

struct RetailLevelObjectHighlights;

// The highlight owners showHighlight0x316d09 reaches outside the LevelObject.
class RetailLevelObjectHighlightHost {
  public:
    virtual ~RetailLevelObjectHighlightHost() = default;
    // Original main ISceneNode::removeChild(highlight) vtable+0x70 (0x2731f5) of the icon < 0
    // path (and of Character's blood puddle): the nested edge showHighlight(icon >= 0) made
    // with ISceneNode::addChild 0x273479.
    virtual void removeChild(RetailActorScene &main, RetailActorScene &highlight) = 0;
    // OG-282: LevelObject::s_highlights / s_highlightsIcons (.bss 0x4b8930 / 0x4b8934), the
    // tables LevelObject::loadHighlights 0x316a85 fills (RetailLevelObjectHighlights,
    // retail_world_resources.h). The default is a host that owns no such tables: it throws,
    // naming them.
    virtual const RetailLevelObjectHighlights &highlightTables();
};

// The genuine Lock owner: the same object the Player rich target host returns,
// plus the fresh Lock+4 identity read that disable performs.
class RetailLevelObjectLock : public RetailPlayerTargetLock {
  public:
    virtual bool targets(const RetailTargetEntity &) = 0;
};

// Each call resolves the genuine current owner, as the original getters do.
class RetailLevelObjectTargetHost {
  public:
    virtual ~RetailLevelObjectTargetHost() = default;
    // PlayerTest::GetPlayer0x300dc9 -> the Player's ONE common Character
    // target (Player+264). Original dereferences without a NULL check, so a
    // host without a Player must throw, not return a substitute.
    virtual RetailCharacterTarget &player() = 0;
    virtual RetailLevelObjectLock &lock() = 0; // Lock::getInstance0x2fd1cd.
};

// Original owned PhysicAttributes*. Its genuine implementation's destructor is
// ~PhysicAttributes0x321325 (body/fixture teardown); no default is provided.
class RetailLevelObjectPhysics {
  public:
    virtual ~RetailLevelObjectPhysics() = default;
};

// Borrowed genuine owners; all required, all outlive every LevelObject.
struct RetailLevelObjectWorld {
    RetailLevelObjectTables &tables;
    const CityMetatypeCatalog &metatypes;
    RetailGameObjectManagerLists &gom;
    RetailScenePoolManager &pools;
    RetailActorGraph &graph; // Application device scene manager / root.
    RetailLevelObjectTargetHost &targets;
    RetailLevelObjectHighlightHost &highlights;
};

// The canonical base of every game entity: ONE physical object that is both
// the target entity and the intrusive list entity (and the pool owner). It
// must be owned by exactly one std::shared_ptr held by its manager lifetime;
// target fields stay weak. C++ destruction IS original D2 (see destructor).
class RetailLevelObject : public RetailTargetEntity,
                          public RetailGameObjectListEntity,
                          public RetailScenePoolOwner,
                          public std::enable_shared_from_this<RetailLevelObject> {
  public:
    static constexpr std::uint8_t unresolvedMetatype = 255;

    explicit RetailLevelObject(RetailLevelObjectWorld &); // ctor0x3167a5
    // Original D2 0x3172e5, run synchronously when the manager releases its
    // unique ownership (derived destructors first): highlight return, pooled
    // dropSceneNode (repeating the highlight return) or remove+drop, name,
    // physics. Never unlinks, never clears Player/Lock targets, no GOM call.
    ~RetailLevelObject() override;

    // Vtable slots 0 / 4 / 8.
    virtual RetailActorScene *grabSceneNode(std::int32_t id, void ***params);
    virtual void dropSceneNode();
    void setupSceneNode(int poolID, RetailActorScene &, int parameterCount,
                        void **parameters) override; // Original empty body.
    virtual void warmUp();                            // 0x14, original empty.
    virtual void onSpawn();                           // 0x18
    virtual void onDespawn();                         // 0x1c
    virtual void setSpawnType(std::int32_t);          // 0x20, original empty.
    // 0x24: s_type[metatype] here only. A Vehicle (+788) and a Character (+268) answer the spawn type they store
    // (a used or parked car: 11, not 3), so an object's kind is levelCategory() below, never this (OG-670).
    virtual std::int32_t getSpawnType();
    // 0x38 GetRight0x317855 / 0x3c GetFront0x31782d: negated first/second
    // columns of the scene's CACHED absolute matrix (sign-bit flips).
    virtual RetailActorHeadingPoint getRight();
    virtual RetailActorHeadingPoint getFront();
    virtual void setPosition(const std::array<float, 3> &);         // 0x40
    virtual void setRotationEuler(const std::array<float, 3> &deg); // 0x44
    virtual void setRotation(const RetailSceneQuaternion &);        // 0x48
    // 0x58 GetSpeed 0x2f1431: the base returns 0.0f. Vehicle (0x307ba5) is the only override in the
    // ELF; Character, NPC, PlayerTest, Item, Checkpoint, Shop, Path, Transformation, SceneCamera,
    // Rocket and Weapon keep the base slot.
    virtual float getSpeed() const;
    virtual void clearPhotographed();                 // 0x64, original empty.
    virtual void enable();                            // 0x74
    virtual void disable();                           // 0x78
    // Original showHighlight0x316d09 (OG-282: both paths).
    // icon >= 0: +44 = s_highlightsIcons[icon] and pool = s_highlights[icon] are read first,
    //   always; then nothing more while a highlight (+20) is held or without a scene (+16).
    //   Else SceneNodeManager::grab(pool, NULL, 0, NULL) 0x322389; +20 = it, byte +48 = the
    //   pool's low byte; GS3DStuff::SetMaterialFlag 0x2dc0ed (2 / 4 / 16, true); scene->addChild
    //   0x273479 (the OG-244 nested edge, holding the pool's reference); setVisible(true);
    //   (*getAnimators().begin())->getTimelineCtrl()->setLoop(true); setRelativeTransformation
    //   (identity) 0x274185; updateAbsolutePosition(false).
    // icon < 0: highlight->setVisible(false); with a pool (+48 != 255): scene->removeChild
    //   (highlight) when there is a scene, then SceneNodeManager::drop(+48, highlight) 0x3219cd;
    //   a true drop clears +20.
    void showHighlight(std::int32_t icon);

    // Load0x316fed with the GameObjectBasic decoded by readCityGameObjectBasic.
    // Takes ownership of its strings. Factory WarmUp is the caller's next step.
    void load(CityGameObjectBasic data, RetailLevelObjectFactory &factory);

    // RetailTargetEntity / RetailGameObjectListEntity.
    RetailActorHeadingPoint getPosition() override; // GetPosition0x31684d (cached absolute)
    // LevelObject::s_type[byte +0x24], the raw table read of every original caller; not the vt+0x24 getSpawnType (OG-670).
    std::int32_t levelCategory() override { return owners.tables.category[metatypeByte]; }
    void update(std::int32_t elapsed) override;     // Update0x316cc1
    const char *name() const override { return ownedName ? ownedName->c_str() : nullptr; }
    void setName(std::string_view) override;        // SetName0x316941
    // `if (name) delete[] name; name = NULL` (LevelObject +28): derived Loads (Item::Load0x2fc6bd,
    // OG-155) and SpawnPoint's inline release (0x3066a8 / 0x30690a, OG-201).
    void releaseName() noexcept { ownedName.reset(); }
    std::int32_t metatype() override;               // GetMetatype0x316a51
    bool isDead() override { return true; }         // Base 0x2f74f5 returns 1.

    // Rejects (throws) unless the manager's shared_ptr is the only strong
    // owner: an active serial target lease or other owner blocks destruction.
    void preflightDestroy() const;

    std::uint32_t flags() const { return flags4; }
    // The faithful LevelObject +4 store (`str rX, [obj, #4]`) of a caller that computed the word itself:
    // OG-211 Explosion::applyExplosionDamage 0x32f769's `flags4 &= ~2` on a dead victim; OG-220
    // Script::executeCommand's +4 = +4 | 0x400, Item::place 0x2fc61e and Shop::unlock 0x306166 `ldr; orrs #1; str`.
    void storeFlags4(std::uint32_t value) { flags4 = value; }
    bool enabled() const { return flags4 & 1; }
    RetailActorScene *sceneNode() const { return scene; }
    // OG-685: the reference this object holds on its +16 scene from Load's constructScene until its destructor
    // (0x3172e5), whether or not the scene has a parent. NULL for a pooled scene (the pool holds that one).
    const std::shared_ptr<RetailActorScene> &constructedScene() const { return constructed; }
    RetailActorScene *highlightNode() const { return highlight; }
    std::uint8_t highlightPool() const { return highlightPoolId; }
    std::uint8_t cachedMetatype() const { return metatypeByte; }
    std::int32_t listSelector() const { return selector; }
    std::int32_t highlightIcon() const { return icon; }
    RetailLevelObjectPhysics *physics() const { return physicAttributes.get(); }

  protected:
    RetailLevelObjectWorld &world() const { return owners; }
    // Producer boundaries for unported derived/highlight code. They record the
    // genuine result of the producer's own work; they create nothing.
    void adoptPhysics(std::unique_ptr<RetailLevelObjectPhysics>);
    // Records a highlight a producer already grabbed from `pool` and attached under the main
    // scene: the record half of showHighlight(icon >= 0), without its grab or edge.
    void attachHighlight(std::uint8_t pool, RetailActorScene &node);
    // Derived original writes of the LevelObject flags4 word (Character init,
    // clean, hide/show, OnSpawn/OnDespawn) and of its PhysicAttributes* field
    // (Character::cleanPhysic deletes it and stores NULL).
    void setFlags(std::uint32_t);
    void releasePhysics() noexcept;
    // OG-158 PlayerTest stores: the ctor's objectType byte (+36 = 254) and switchContext's
    // `sceneNode = constructScene(...)` / `sceneNode = inactiveContextNodes[context]` (+16).
    void storeObjectType(std::uint8_t value) { metatypeByte = value; }
    void storeSceneNode(std::shared_ptr<RetailActorScene> value) { replaceScene(std::move(value)); }

  private:
    // GameObjectManager::CreateGameObjectFromMetatype0x315969 stores the indexed
    // metatype ID to byte36 only after LoadGameObject (including WarmUp) returns.
    friend class RetailGameObjectManager;
    // OG-192: ScriptManager's static stores the flags4 0x20 (shown on the minimap) bit.
    friend void retailScriptManagerDisplayOnMinimap(RetailMiniMap *, RetailLevelObject &, bool, bool);
    void overwriteMetatype(std::uint8_t index) { metatypeByte = index; }
    std::uint8_t poolId() const { return owners.tables.poolId[metatypeByte]; }
    void releaseConstructedScene() noexcept;
    void replaceScene(std::shared_ptr<RetailActorScene>);

    RetailLevelObjectWorld &owners;
    std::uint32_t flags4 = 0;
    RetailActorScene *scene = nullptr;     // Current scene identity (+16).
    // Construction reference when `scene` came from Load construction, not a pool.
    std::shared_ptr<RetailActorScene> constructed;
    RetailActorScene *highlight = nullptr; // Pool-owned highlight (+20).
    std::unique_ptr<RetailLevelObjectPhysics> physicAttributes;
    std::optional<std::string> ownedName;
    std::uint8_t metatypeByte = unresolvedMetatype; // +36, 255 = unresolved.
    std::int32_t selector = -1, icon = -1;
    std::uint8_t highlightPoolId = RetailLevelObjectTables::noPool;
};

// OG-350: LevelObject::isVisibleOnScreen 0x31696d. vt+0x5c getSkinMesh (LevelObject 0x0 base: NULL; Character
// +172; Vehicle its skinned mesh) NULL -> false; else CameraManager::getInstance 0x332539 ->getCamera 0x331dd5
// ->getViewFrustum (vt+0x150) is read first, then the mesh vt+0x34 getTransformedBoundingBox, and the answer is
// SViewFrustum::intersects 0x2178cd (the bounding-box overlap, then the six planes: retailBatchFrustumIntersects).
// `viewFrustum` resolves the camera's current SViewFrustum (called only for a non-NULL mesh).
class RetailActorSceneNode;
struct RetailVisibilityFrustum;
bool retailLevelObjectIsVisibleOnScreen(RetailActorSceneNode *skinMesh,
                                        const std::function<const RetailVisibilityFrustum &()> &viewFrustum);

// OG-431: LevelObject::Load's scene statements, shared with CityRender's NPC gun scenes (city_combat_draw.h; Weapon::Load
// 0x330665 runs LevelObject::Load over the weapon record with CGameFactory). retailLevelObjectRotation is
// SetRotation(vector3d) 0x316bc5's euler quaternion (degrees times the float 0.017453292f). retailLevelObjectSceneState
// is step 5 on the scene root before its root addChild: SetMaterialFlag 2 / 4 / 16 true, setColor(0xff000000, 3),
// setColor(0xffffffff, 0 / 1 / 2), setScale(scale), setVisible((flags4 & 3) == 3), updateAbsolutePosition(false).
RetailSceneQuaternion retailLevelObjectRotation(const std::array<float, 3> &degrees);
void retailLevelObjectSceneState(RetailActorSceneNode &root, const std::array<float, 3> &scale, std::uint32_t flags4);
