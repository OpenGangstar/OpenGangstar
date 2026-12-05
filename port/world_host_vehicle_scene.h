#pragma once

// OG-193 (HOST_INVENTORY.md cluster K08): RetailWorldVehicleScene, the vehicle-scene part of the
// world hosts: the RetailVehicleHost scene, material, sound-teardown and timeline callees of
// Vehicle::Load 0x30ff41 / loadExplosion 0x309045 / setupSceneNode 0x309a4d / grabSceneNode 0x310499
// / Update 0x313b01 / explode 0x3130a1 / repair 0x30b9a5 / ~Vehicle 0x311499. RetailWorldSession composes
// it (vehicleScene()). The K08 RetailVehicleHost facade (the application's; no production file yet, the
// rig facades of tests/world_session.cpp and tests/world_host_player.cpp) forwards each override of
// the same name to this part, as it forwards the K09 ones to RetailWorldVehiclePhysics
// (world_host_vehicle_physics.h). See VEHICLE.md "OG-193".
//
// Native owners:
//   constructAnimator / animatorTimeline / rootRecord   RetailVehicleSceneBindings (OG-169)
//   texture                                             RetailVideoDriverTextures::getTexture (OG-191)
//   sceneOperations    RetailActorAnimationHost over the CCarFactory construction (OG-186) that owns the
//                      pooled scene, the scene manager root and the anim_ingame globals
//   gameFactory        the session's CGameFactory (RetailColladaSceneFactory, OG-186)
//   setColor / setAlpha / setMaterialFlag / setMaterialType   setRetailActorColor / setRetailActorAlpha /
//                      setRetailActorMaterialFlag / setRetailActorMaterialType (GS3DStuff::SetColor 0x2ded05 /
//                      SetAlpha 0x2df34d / SetMaterialFlag 0x2dc0ed / SetMaterialType 0x2dc0a5, OG-234)
//   resetTransform     ISceneNode::resetTransform 0x272ae1 / collada::CSceneNode::resetTransform 0x2aed95
//                      (retailVehicleSceneResetTransform below)
//   stopCarSounds / updateCarSounds / destroyCarSounds   RetailVehicleSoundFeed / RetailCarSounds
//   vehicleDestroyed   RetailEventManager (EvVehicleDestroyed 20)
//   displayOnMinimap   retailScriptManagerDisplayOnMinimap over the application MiniMap
//   startExplosionAnimation / removeExplosionAnimation (K09, closed here)   the vehicle's
//                      RetailColladaAnimator and its RetailTimeline
//   timeline (K09, closed here) / jumpTimeline / setTimelineScale / setTimelineLoop   the node's first
//                      animator's RetailTimeline (retailFirstAnimatorTimeline; OG-246: the pooled
//                      CGameFactory roots carry their constructScene(true) animator)
//
// Other clusters' callees are constructor dependencies: the K12 SoundManager (carSoundCallbacks,
// stop, radio) and the texture-filter owner of GS3DStuff::SetMaterialFiltering 0x2dc4a9 (the ITexture
// filter fields K04's RetailWorldPlayerContext keeps by texture name). addPooledChild (OG-248) is
// grabSceneNode's mount->addChild 0x273479 over RetailActorGraph's OG-244 nested scene edge (the
// pooled scene moves from its current parent under the vehicle-scene mount).

#include "retail_vehicle.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

class CarSoundCallbacks;
class RetailActorAnimationGlobals;
class RetailActorGraph;
class RetailActorScene;
class RetailActorSceneNode;
class RetailEventManager;
class RetailMiniMap;
class RetailPlayerObject;
class RetailScenePoolFactory;
class RetailTimeline;
class RetailVehicleSceneBindings;
class RetailVideoDriverTextures;

// K12 (SoundManager): the calls the K08 sound teardown reaches. The radio pair (radioStationIndex
// +0x34, stopRadio 0x353389) is the OG-165 RetailVehicleRadioAudio that the vehicle's
// RetailVehicleRadio::saveAndStopRadio reads.
class RetailVehicleSceneSound : public RetailVehicleRadioAudio {
  public:
    // CarSounds::s_SoundCallbacks as Vehicle::RegisterCarSoundsCallbacks 0x3083a5 installs them.
    virtual CarSoundCallbacks &carSoundCallbacks() = 0;
    virtual void stop(std::int32_t id, std::int32_t channel, std::int32_t fadeMs) = 0; // SoundManager::stop 0x353375
};

// The ITexture filter-field owner of GS3DStuff::SetMaterialFiltering 0x2dc4a9(node, bilinear,
// trilinear) (world_host_player.h RetailTextureFilterState; K04 keeps it by texture name until
// RetailVideoDriverTextures carries the fields). The call is the node-level one: the node, then every
// child, recursively.
class RetailVehicleSceneTextureFiltering {
  public:
    virtual ~RetailVehicleSceneTextureFiltering() = default;
    virtual void setMaterialFiltering(RetailActorSceneNode &, bool bilinear, bool trilinear) = 0;
};

struct RetailWorldVehicleSceneOwners {
    // ---- the session's owners, resolved per call (they exist only once the session does)
    std::function<RetailVehicleSceneBindings &()> bindings; // RetailWorldSession::vehicleSceneBindings
    // The live CCarFactory construction that owns a pooled vehicle scene (RetailColladaSceneFactory::
    // owner of the session's carFactory); NULL for a scene it did not build.
    std::function<std::shared_ptr<RetailActorScene>(RetailActorScene &)> sceneOwner;
    std::function<RetailScenePoolFactory &()> gameFactory;  // CGameFactory::getInstance 0x2db9a9
    std::function<RetailActorGraph &()> graph;              // the scene manager root
    std::function<RetailActorAnimationGlobals &()> animation; // Character's anim_ingame globals
    std::function<RetailEventManager &()> events;           // Application +0x38 (RetailSessionHost::events)
    std::function<RetailPlayerObject *()> player;           // PlayerTest::GetPlayer 0x300dc9 (NULL before step 9)
    // ---- application owners
    RetailVideoDriverTextures &textures; // IVideoDriver getTexture (CTextureManager)
    RetailMiniMap *minimap;              // Application +0x4c (CHudManager) +0x88; may be NULL
    // ---- other clusters
    RetailVehicleSceneSound &sound;                // K12
    RetailVehicleSceneTextureFiltering &filtering; // K04 texture-filter owner
};

// ISceneNode::resetTransform(recursive) on a node of `scene` (vt+0xf8). The runtime classes that
// derive collada::CSceneNode (containers 'daen', CRootSceneNode / CustomBillboardSceneNode 'daer') run
// CSceneNode::resetTransform 0x2aed95: with an SNode (+0x16c; natively the node's authored source
// index) setPosition(SNode +0xc), setRotation(SNode +0x18), setScale(SNode +0x28), then, when
// recursive, every child's resetTransform(true) in list order. Every other class (mesh, skin, particle,
// light, force) inherits ISceneNode::resetTransform 0x272ae1, which is `bx lr`.
// OG-344: a CustomBillboardSceneNode's ctor 0x2f7bf1 stores its SNode argument as that +0x16c word
// (+0x1d0 of the object, its +0x64 CSceneNode subobject), so it resets to its own SNode TRS like a
// container; a scene root (CRootSceneNode(db): CSceneNode(db, NULL), ctor 0x29d18e) has none, whether
// it is `scene`'s root or a pooled scene's root that grabSceneNode mounted below +16 (OG-248; the retail
// repair reaches those, no billboard). A child carrying an addChild edge resolves its own and its
// descendants' SNodes in its own scene's source.
void retailVehicleSceneResetTransform(const RetailActorScene &scene, RetailActorSceneNode &node, bool recursive);

// VehicleExplosionAnimCallback (Vehicle.cpp): static_cast<Vehicle *>(userData)->postExplosion().
void retailVehicleExplosionAnimCallback(RetailTimeline &, void *vehicle);

class RetailWorldVehicleScene {
  public:
    explicit RetailWorldVehicleScene(const RetailWorldVehicleSceneOwners &);
    RetailWorldVehicleScene(const RetailWorldVehicleScene &) = delete;
    RetailWorldVehicleScene &operator=(const RetailWorldVehicleScene &) = delete;

    // ---- K08 part of RetailVehicleHost (the K08 facade forwards these overrides)
    const RetailLevelObject *player(); // PlayerTest::GetPlayer 0x300dc9 as the Character (NULL allowed)
    std::shared_ptr<RetailActorSceneAnimator> constructAnimator(const std::string &resource);
    const void *animatorTimeline(RetailActorSceneAnimator &);
    // The RetailVideoDriverTextures::Texture record getTexture(name) returned (NULL for a texture the
    // driver could not open): the ITexture identity setupSceneNode stores in words 7 / 8.
    const void *texture(const std::string &name);
    void *rootRecord(RetailActorScene &);
    std::unique_ptr<RetailActorAnimationSceneHost> sceneOperations(RetailVehicle &, RetailActorScene &);
    RetailScenePoolFactory &gameFactory();
    CarSoundCallbacks &carSoundCallbacks();
    bool hasNode(RetailVehicle &, RetailVehicleNode);
    void setVisible(RetailVehicle &, RetailVehicleNode, bool);                      // ISceneNode vt+0x50
    void setMaterialType(RetailVehicle &, RetailVehicleNode, std::int32_t type);    // GS3DStuff 0x2dc0a5
    void setMaterialFlag(RetailVehicle &, RetailVehicleNode, std::int32_t flag, bool);
    void setAlpha(RetailVehicle &, RetailVehicleNode, std::uint8_t alpha, std::int32_t color);
    void setColor(RetailVehicle &, RetailVehicleNode, std::uint32_t argb, std::int32_t color);
    void setMaterialFiltering(RetailVehicle &, RetailVehicleNode, bool bilinear, bool trilinear);
    void resetTransform(RetailVehicle &, RetailVehicleNode);                        // vt+0xf8(true)
    // OG-246: the first-animator timeline rows (the pooled repairGlass / repairLight roots' animator).
    std::optional<RetailVehicleTimeline> timeline(RetailVehicle &, RetailVehicleNode); // K09 row closed here
    void jumpTimeline(RetailVehicle &, RetailVehicleNode, std::int32_t time);       // vt+0xc
    void setTimelineScale(RetailVehicle &, RetailVehicleNode, float scale);         // vt+0x48
    void stopSound(std::int32_t id);                                                // stop(id, -1, 0)
    // _cleanupSounds 0x309124: the vehicle's RetailVehicleRadio::saveAndStopRadio (+196 = radioStation;
    // stopRadio) over the K12 dependency.
    void saveAndStopRadio(RetailVehicle &);
    void stopCarSounds(RetailVehicle &);     // _cleanupSounds 0x309152: +448 = 2
    void updateCarSounds(RetailVehicle &, float enginePitchSpeed, std::uint32_t gear); // 0x30822d
    void vehicleDestroyed(RetailVehicle &);  // EventManager::raise(EvVehicleDestroyed(this)) 0x35494d
    void displayOnMinimap(RetailVehicle &, bool visible, bool animate); // ScriptManager 0x33e975
    void destroyCarSounds(RetailVehicle &);  // ~Vehicle 0x311566: delete carSounds / carSoundParameters
    void dropExplosionAnimator(RetailVehicle &); // ~Vehicle 0x3115e6: explosionAnimator->drop()
    void setNodePosition(RetailVehicle &, RetailVehicleNode, const RetailVehiclePoint &); // vt+0xb4
    void setTimelineLoop(RetailVehicle &, RetailVehicleNode, bool loop);            // vt+0x40
    void addPooledChild(RetailVehicle &, RetailActorSceneNode &mount, RetailActorScene &child); // addChild 0x273479

    // ---- K09 rows closed here (OG-197 open rows that are this part's scene operations)
    // explode 0x31312a..0x313160: sceneNode vt+0x7c addAnimator(explosionAnimator), then on
    // explosionTimeline: vt+0x10 setClip(0), vt+0x40 setLoop(false), vt+0xc jumpTo(+0x10 startTime),
    // callback (+8) = VehicleExplosionAnimCallback, callbackData (+0xc) = this.
    void startExplosionAnimation(RetailVehicle &);
    // repair 0x30ba0a: sceneNode vt+0x80 removeAnimator(explosionAnimator).
    void removeExplosionAnimation(RetailVehicle &);

    // The node a RetailVehicleNode names on this vehicle (grabSceneNode's identities and the
    // LevelObject scene root); NULL for an absent one.
    static RetailActorSceneNode *nodePointer(RetailVehicle &, RetailVehicleNode);

  private:
    RetailActorSceneNode &node(RetailVehicle &, RetailVehicleNode, const char *caller);
    RetailTimeline &explosionTimeline(RetailVehicle &, const char *caller);
    RetailTimeline &firstTimeline(RetailVehicle &, RetailVehicleNode, const char *call);
    RetailWorldVehicleSceneOwners o;
};
