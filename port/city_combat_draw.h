#pragma once

// OG-431: the armed-combat scene state CityRender (the switch-off frame, vulkan.cpp) draws for the CityPlayback fight
// (city_view.h, OG-422): the gun scenes in the NPC hands with their muzzle flashes, the BulletTraceManager traces and
// impacts, and the CHudManager HitWarning layers. COMBAT.md "OG-431" and ACTOR_RENDERING.md list the evidence.
//
// Nothing here is a second copy of the session's code:
//   * the gun scene is LevelObject::Load's (CGameFactory construction, retailLevelObjectRotation and
//     retailLevelObjectSceneState, retail_level_object.h) and Weapon::Load 0x330665 / loadWeaponFlash 0x3305c9 /
//     drawMuzzleFlash 0x330311 are RetailWeaponState's (retail_weapon_manager.h), run on this file's scene host;
//   * the muzzle flash and impact scenes are retailConstructDefaultFactoryScene's, WepaonAnimCallback 0x3302fd is
//     retailWepaonAnimCallback, and BulletTraceManager's impact and driver calls are RetailBulletTraceSceneHost's
//     (retail_weapon_effects.h), the body the session boundary derives from too;
//   * the trace draw is retailBulletTraceVertexDraw's (world_host_boundary.h), the conversion the session frame
//     submits.
// What is CityRender's own is the hand: city_view's actors are CityActor skins, not RetailActorScenes, so the gun
// root hangs from the hand weapon node's absolute transformation poseCityActors reports (CityArmedHand) instead of
// an ISceneNode parent (NPC::attachWeaponToHand 0x2fd4bd's addChild).

#include "city_view.h"
#include "retail_actor_graph.h"
#include "retail_actor_scene_draw.h"
#include "retail_material_renderer.h"
#include "retail_weapon_effects.h"
#include "retail_weapon_manager.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class FileSystemBase;
class RetailActorLoadedResource;
class RetailActorScene;
class RetailActorSceneNode;
class RetailColladaAnimatorDatabase;
class RetailColladaSceneFactory;
class RetailHudHitWarning;

// One CityVertex of an S3DVertex (position already in world space): the colour word through retailMaterialRgba.
CityVertex cityDriverVertex(const RetailBillboardVertex& source, const std::array<float, 3>& position);

// One scene's retailActorSceneDrawList appended to the frame's combined list (indices and registrations rebased): the
// merge CityRender's actor pass runs for every RetailActorScene it draws.
void cityAppendActorDrawList(RetailActorDrawList& frame, RetailActorDrawList list);

// BulletTraceManager::render 0x2f09c5's recorded draw as a CityRender actor-list surface: retailBulletTraceVertexDraw's
// vertices (identity world) and indices appended to `list`, one additive (type 13) surface with the neutral texel (the
// ctor sets no texture) and the recorded SMaterial state, registered in the transparent list (pass 6) with the
// manager node's sort origin (its absolute position, the scene-root origin).
void cityAppendBulletTrace(RetailActorDrawList& list, const RetailBulletTraceDraw& draw);

// HitWarning::draw2d 0x328640's commands as CityRender's layers: for each positive timer i, frames[i] (116 + i) at
// (0, 0) with the s_global_color alpha = the timer's low byte (r = g = b = 255), in timer order.
struct CityHitWarningLayer {
    int32_t frame;
    float alpha;
};
std::vector<CityHitWarningLayer> cityHitWarningLayers(const RetailHudHitWarning&);

class CityCombatDraw final : public RetailBulletTraceSceneHost {
  public:
    struct Owners {
        FileSystemBase& files;                    // CResFileManager
        RetailColladaAnimatorDatabase& animators; // constructScene(bool) 0x297d8d's DefaultFactory database
        RetailColladaSceneFactory& gameFactory;   // CGameFactory::getInstance 0x2db9a9 (the guns)
        const std::map<uint32_t, CityWeaponMetatype>& weapons; // the metatypes.gmap weapon records (copied)
    };
    // BulletTraceManager() 0x2f0f89's scene part: its SMaterial and its 8 hidden "./beretta_flash.bdae" impacts,
    // added to this frame graph's root.
    explicit CityCombatDraw(const Owners&);
    ~CityCombatDraw() override;
    CityCombatDraw(const CityCombatDraw&) = delete;
    CityCombatDraw& operator=(const CityCombatDraw&) = delete;

    // The frame's armed bodies (poseCityActors): a body seen for the first time with a weapon type gets its
    // WeaponManager::createWeapon 0x33172d Weapon (LevelObject::Load plus Weapon::Load on this host) and
    // NPC::equipWeapon 0x2fe269's attachWeaponToHand (gun setVisible(true)); a body that left the list, or whose
    // weapon changed, releases its Weapon (~Weapon 0x3304f1). Each gun root then takes hand * its LevelObject::Load
    // relative transformation, and a new Weapon::drawMuzzleFlash time (CityArmedHand::muzzleShownMs) runs
    // drawMuzzleFlash 0x330311 on that flash. Then the root's OnAnimate at `timeMs` (the flash and impact timelines).
    void update(const std::vector<CityArmedHand>& hands, uint32_t timeMs);

    // The frame's scene draws in root order (impacts, then each body's gun and second gun, each drawing the flash
    // under its flash_dummy_gun-node) and, after `renderTraces` ran BulletTraceManager::render through this host, its
    // trace surface. Mutates the scenes as retailActorSceneDrawList does.
    RetailActorDrawList drawList(const std::function<bool()>& renderTraces);

    // The surfaces every scene this object can show would draw (each weapon metatype's gun, second gun and flash,
    // the impacts, and a trace), for CityRender's texture reservation before prepareCityMaterialTextures.
    std::vector<CitySurface> reservationSurfaces();

    // BulletTraceManager::render's getActiveCamera()->getAbsolutePosition() (vt+0xb8): CityRender's camera eye.
    void setCameraPosition(const RetailEffectPoint& eye) { camera = eye; }
    RetailEffectPoint cameraAbsolutePosition() override;
    std::int32_t traceRand48() override; // PlayBulletTrace runs on CityPlayback's own host: throws

    const RetailMaterialRendererRegistry& registry() const { return renderers; }
    std::size_t armedCount() const { return armed.size(); }
    // The live gun / flash scenes of `name` (the tests); NULL when the body carries none.
    RetailActorScene* gunScene(const std::string& name, bool second = false) const;
    RetailActorScene* flashScene(const std::string& name, bool second = false) const;
    RetailActorScene& impactScene(std::size_t i) const { return *impacts.at(i); }

  protected:
    RetailActorScene& bulletImpact(std::size_t i) override { return *impacts.at(i); }
    const RetailBillboardMaterial& bulletTraceMaterial() override { return material; }
    std::optional<RetailBillboardMaterial>& driverMaterial() override { return pendingMaterial; }
    void recordBulletTraceDraw(const RetailBulletTraceDraw& draw) override { traceDraws.push_back(draw); }

  private:
    class SceneHost;
    struct Armed;
    std::unique_ptr<Armed> createArmed(const CityArmedHand& hand);
    static void appendScene(RetailActorDrawList& frame, RetailActorScene& scene, const RetailMaterialRendererRegistry&);

    FileSystemBase& files;
    RetailColladaAnimatorDatabase& animators;
    RetailColladaSceneFactory& gameFactory;
    std::map<uint32_t, CityWeaponMetatype> weapons;
    RetailActorGraph graph; // the scene manager root these scenes hang from
    RetailMaterialRendererRegistry renderers;
    RetailBillboardMaterial material;
    std::optional<RetailBillboardMaterial> pendingMaterial;
    std::shared_ptr<RetailActorLoadedResource> impactResource;
    std::vector<std::shared_ptr<RetailActorScene>> impacts;
    std::unique_ptr<SceneHost> host;
    std::vector<std::unique_ptr<Armed>> armed;
    std::vector<RetailBulletTraceDraw> traceDraws;
    std::optional<RetailEffectPoint> camera;
    uint32_t now = 0;
};
