#pragma once

#include "city_assets.h"
#include "retail_actor_scene.h"
#include "retail_timeline.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

class FileSystemBase;
class RetailActorDeformationPipeline;
class RetailDeformationMesh;

// OG-169: irr::collada::CSceneNodeAnimator, the one native animator core of
// CColladaDatabase::constructAnimator 0x298069. Vehicle::loadExplosion 0x309045
// (./anim_car_explode.bdae) and Vehicle::setupSceneNode 0x309a4d (the Tuning door
// animations) use it directly (create); Character's plain ./anim_ingame.bdae
// animator is the derived RetailActorPose. See WORLD_LOAD.md "OG-169".
//
// Construction (CColladaFactory::createAnimator 0x29d395 -> ctor 0x2af7c9, then
// constructAnimator() const 0x297c51): weight 1, mode 0, byte +0x34 = the
// library's common-cache word != 0; one SBinding per library track
// (readCityAnimationLibrary already applied constructAnimation's class choice).
// addAnimationTrack 0x2af67d per track: the range start/end (+0x38/+0x3c) become
// the float-compared minimum first / maximum last key time, the length (+0x14)
// the float-compared maximum of float(last) - float(first), and the tail calls
// getTimelineCtrl (vt+0x44)->setRange(+0x38, +0x3c) (vt+0x50) on the attached
// timeline. On a clip-backed RetailTimeline setRange ignores its arguments and
// jumps to the stored clip start, exactly as the original; the native animator
// performs that call whenever a timeline is attached.
//
// Binding (ISceneNodeAnimator::onBind 0x2b3bc1 / forceBind 0x2b3615): the same
// root is a no-op; another root is stored and every slot is resolved by its target
// UID below it. Position / PositionZ bind the local position with mask 4,
// quaternion the rotation with mask 2, scale the scale with mask 1, visibility
// the node itself (only the bound-list retain, node vt+0x88, no mask). The root's
// vt+0xd4 call at the start of forceBind is a side-effect-free getter whose result
// is overwritten (0x2b3636). onUnbind (forceUnbind 0x2b3441) clears the slots
// whose target UID equals the callback node's UID; the root field stays.
//
// animateNode 0x2af0a1 / applyAnimationValues 0x2af335: updateTime 0x2b3300
// (timeline update; the events track is NULL, the reader rejects any other),
// then the time is the timeline's integer time, or (timeline detached) the
// unsigned time modulo the length. Every bound slot runs
// CAnimationTrack::applyValue(time, target, scratch, mode != 1): interpolation
// also needs the sampler selector; a weight other than exactly 1 takes the
// weighted applyValue, whose applyKeyBasedValue slots 0x28d6a5 / 0x28d6ad are
// empty (key search only). CVisibility::applyKeyBasedValue 0x296129 / 0x296141
// set node->setVisible(key[k] >= 1.0f) for the selected key k.
//
// OG-246, the two track classes the CGameFactory particle / light scenes add (constructAnimation
// 0x297495; both inherit CAnimationTrack::applyValue(int, void*, int&, bool) 0x28da89 at vt+0x44 and the
// weighted 0x28d89d at vt+0x54, whose weighted applyKeyBasedValue slots are the same empty 0x28d6a5 /
// 0x28d6ad):
//  * CColorCommonVirtual<...CColorMaterialDiffuseApplyValueEx...> (properties 21..25; vtables 0x498438
//    whole SColor, 0x498560 alpha, and the red / green / blue component classes). forceBind 0x2b3690:
//    IRootSceneNode::getLibraryEffect 0x2b34a5 (the root library list +0x40 in insertion order, the
//    first CMaterial whose SMaterial's SEffect UID equals the track target) then CMaterial::get()
//    0x2a2625: the slot is that material's SMaterial (RetailActorMaterial::state()). applyKeyBasedValue
//    (0x298e41 / 0x298f2d whole, 0x298f4d / 0x299079 alpha) builds the SColor (sampleRetailColorTrack) and
//    writes it as the current diffuse color (+0x54) with the dirty / color-material update of
//    RetailMaterialState::setColor(color, 0).
//  * CFloat (vtable 0x4996b8; properties 28..32, 34..38, 40..46). forceBind 0x2b36c6..0x2b3a28:
//    IRootSceneNode::getParticleSystem 0x2b31a5 (the root particle list +0x10, the first node whose
//    getUID, the SEmitter name, equals the target), then the IParticleContext parameter map (+0x10)
//    entry of the property's name ("BirthRate", ...): the slot is that float. CFloat::getKeyBasedValue
//    0x29225d / 0x29223d write the key / a + (b - a) * t into it. The native float is the particle
//    system's RetailParticleSettings field, which RetailParticleSystem reads on its next update. The
//    parameters without a RetailParticleSettings field (the PSpin ones, 35..38 and 40) throw at
//    construction.
// Both lookups are no bound-list retain (no node vt+0x88); a NULL result leaves the slot NULL.
class RetailColladaAnimator : public RetailActorSceneAnimator,
                              public std::enable_shared_from_this<RetailColladaAnimator> {
  public:
    // The DefaultFactory composition: the ctor's fresh CTimelineController 0x2b2a5c
    // over the library clips with setClip(0). An empty clip library makes the ctor
    // call setRange with its unwritten +0x38/+0x3c words, so it is rejected.
    static std::shared_ptr<RetailColladaAnimator> create(std::shared_ptr<const CityAnimationLibrary>);
    RetailColladaAnimator(const RetailColladaAnimator &) = delete;
    RetailColladaAnimator &operator=(const RetailColladaAnimator &) = delete;

    void onBind(RetailActorSceneNode &) override;
    void onUnbind(RetailActorSceneNode &) noexcept override;
    void animateNode(RetailActorSceneNode &, std::uint32_t timeMs) override;
    void applyAnimationValues(std::uint32_t timeMs);
    // Explicit slot repair against the current root; scratch is not reset.
    void forceBind();

    // ISceneNodeAnimator vt+0x44 getTimelineCtrl / setTimelineCtrl 0x288249.
    const std::shared_ptr<RetailTimeline> &timeline() const { return attachedTimeline; }
    void setTimeline(std::shared_ptr<RetailTimeline>);

    const CityAnimationLibrary &source() const { return *library; }
    std::uint32_t periodMs() const { return period; }        // +0x14
    std::int32_t rangeStartMs() const { return rangeStart; } // +0x38
    std::int32_t rangeEndMs() const { return rangeEnd; }     // +0x3c
    std::int32_t getMode() const { return mode; }            // +0x0c
    float getWeight() const { return weight; }               // +0x30
    void setMode(std::int32_t value) { mode = value; }
    void setWeight(float value) { weight = value; }
    bool commonCache() const { return library->commonCacheMetadata != 0; } // byte +0x34
    std::size_t bindingCount() const { return bindings.size(); }           // +0x4c
    const RetailActorSceneNode *target(std::size_t index) const { return bindings.at(index).node; }
    // OG-246: a materialColor / emitterParameter slot's target (NULL when unbound or another class).
    const RetailMaterialState *materialTarget(std::size_t index) const { return bindings.at(index).material; }
    const float *parameterTarget(std::size_t index) const { return bindings.at(index).parameter; }
    std::int32_t keyIndex(std::size_t index) const { return bindings.at(index).keyIndex; }
    const RetailActorSceneNode *boundRoot() const { return root; } // +0x10

  protected:
    // Rejects a NULL library and a library without tracks (applyAnimationValues
    // would read its unwritten +0x58 word). `timeline` may be NULL: the derived
    // Character composition attaches its own afterwards.
    RetailColladaAnimator(std::shared_ptr<const CityAnimationLibrary>, std::shared_ptr<RetailTimeline>);
    // Native lifetime checks a derived owner adds before the original bodies.
    virtual void validateBind(RetailActorSceneNode &) {}
    virtual void prepareForceBind() {}
    // The detached branch of applyAnimationValues: time % length (0 is the
    // original __aeabi_uidivmod by zero and throws).
    std::int32_t detachedTime(std::uint32_t timeMs) const;
    // The per-slot apply loop at an already resolved integer time.
    void applyAt(std::int32_t time);
    RetailActorSceneNode *rootNode() const { return root; }

  private:
    struct Binding {
        RetailActorSceneNode *node = nullptr;
        std::array<float, 3> *vector = nullptr;
        std::array<float, 4> *quaternion = nullptr;
        RetailMaterialState *material = nullptr; // CMaterial::get() of the library effect's material
        float *parameter = nullptr;              // the IParticleContext parameter
        std::weak_ptr<const void> records;       // RetailActorScene::recordLifetime for the two above
        std::int32_t keyIndex = 0;
        bool bound() const { return node || material || parameter; }
        void clear() {
            node = nullptr;
            vector = nullptr;
            quaternion = nullptr;
            material = nullptr;
            parameter = nullptr;
            records.reset();
        }
    };
    std::uint32_t colorBaseWord(const CityColorAnimationTrack &) const;
    std::shared_ptr<const CityAnimationLibrary> library;
    std::shared_ptr<RetailTimeline> attachedTimeline;
    RetailActorSceneNode *root = nullptr;
    std::vector<Binding> bindings;
    std::uint32_t period = 0;
    std::int32_t rangeStart = 0, rangeEnd = 0;
    std::int32_t mode = 0;
    float weight = 1;
};

// The static CColladaDatabase::constructAnimator(name, &DefaultFactory) 0x298069:
// CResFileManager::load(name, false, NULL) (a missing file returns NULL, and so
// does the function), then a temporary database {resource, factory} runs
// constructAnimator() const. The file manager's byte +0x18 is cleared around the
// call and restored; it has no native counterpart.
//
// Cache scope: CResFileManager is process-wide. The native owner is one
// application-scoped instance of this class (as RetailActorAnimationGlobals is
// for Character); `library(name)` hands the same decoded library to other users,
// e.g. RetailActorAnimationGlobals(catalog, database.library("./anim_ingame.bdae")).
// RetailActorLoadedResource is the per-model geometry load, not a name-keyed
// resource cache, so it does not hold animation libraries.
class RetailColladaAnimatorDatabase {
  public:
    explicit RetailColladaAnimatorDatabase(FileSystemBase &);
    // NULL for a missing file; otherwise the cached immutable library.
    std::shared_ptr<const CityAnimationLibrary> library(const std::string &name);
    // NULL for a missing file, or when the root has no SAnimation, no frame-list
    // image and no events track (constructAnimator() const 0x297c9e..0x297d7a).
    std::shared_ptr<RetailColladaAnimator> constructAnimator(const std::string &name);
    // OG-235: the tail of CColladaDatabase::constructScene(bool) const 0x297d8d that
    // constructScene(name, factory) 0x297ddc always runs (it passes true, 0x297e18): after a
    // non-NULL constructScene() const root, constructAnimator() const 0x297c51 over the same
    // resource and, when it returns an animator, root->addAnimator (vt+0x7c, 0x297dbe) and the
    // construction reference's drop (0x297dce), so the root list holds the only reference.
    // constructAnimator() const calls the passed factory's createAnimator (vt+0xc, 0x297cb0);
    // CGameFactory, CCarFactory and CGameBillboardFactory all inherit CColladaFactory::
    // createAnimator 0x29d395 (their vtables 0x4a8ae8 / 0x4ab2e8 / 0x4aad20), so the factories
    // share this DefaultFactory animator construction and this database's one library per name.
    // Returns the attached animator (NULL when the resource has none).
    std::shared_ptr<RetailColladaAnimator> attachSceneAnimator(RetailActorScene &, const std::string &name);

  private:
    FileSystemBase &files;
    std::map<std::string, std::shared_ptr<const CityAnimationLibrary>> loaded;
};

// ISceneNodeAnimator vt+0x44 of an animator from constructAnimator, as
// Vehicle::loadExplosion stores it (+956). The animator must be a
// RetailColladaAnimator; the result is its timeline identity.
const void *retailColladaAnimatorTimeline(RetailActorSceneAnimator &);

// OG-246: forceBind 0x2b3614's IParticleContext parameter of a CFloat track property (28..32, 34..38,
// 40..46): its map key, the forceBind case address, and the RetailParticleSettings field (NULL for the
// PSpin parameters, which have no native storage). NULL entry for any other property.
struct RetailEmitterParameter {
    std::uint32_t property;
    const char *name;
    std::uint32_t bindCase;
    float RetailParticleSettings::*field;
};
const RetailEmitterParameter *retailEmitterParameter(std::uint32_t property);

// OG-235: `(*node->getAnimators().begin())->getTimelineCtrl()` (vt+0x44), the first-animator
// timeline that the Vehicle (grabSceneNode 0x3106c4, Update 0x313b3a, getTimeline 0x3097f4),
// CustomBillboardSceneNode::setLength 0x2f7a55 and Lock reads go through. An empty list throws
// (RetailActorSceneNode::firstAnimator); the first animator must be a RetailColladaAnimator (the
// only native vt+0x44 owner, RetailActorPose included); the result may be NULL (a detached
// animator). Borrowed: the animator retains it.
RetailTimeline *retailFirstAnimatorTimeline(const RetailActorSceneNode &);

// The CRootSceneNode record Vehicle::setupSceneNode reads as word 0:
// *(IRootSceneNode +0x28) is the head of the root's morph list, which
// CColladaDatabase::constructMorph 0x293f15 appends to for each constructed
// morph (getMorphingMesh 0x2b341d walks it), and record +8 is that list entry's
// morph. The native morph meshes are created in the same order (each skin's
// source morph), so the record is the composition's process of the scene's first
// morph mesh. For a CarFactory composition that is the CCarMorphingMesh
// (ACTOR_DEFORMATION.md). A scene without a morph has a NULL list head, which the
// original dereferences: that throws.
RetailDeformationMesh &retailRootSceneNodeRecord(const RetailActorDeformationPipeline &);

// The production owner of the three OG-151 step-5 RetailVehicleHost rows
// (WORLD_LOAD.md "Production integration (OG-151)"): a world host forwards
//   constructAnimator(resource) -> constructAnimator (DefaultFactory database),
//   animatorTimeline(animator)  -> animatorTimeline,
//   rootRecord(scene)           -> rootRecord,
// after the CarFactory factory that built a vehicle scene registers its
// composition (Vehicle::Load and the vehicle pools pass CCarFactory). The
// record is the registered composition's; a scene nobody registered throws.
class RetailVehicleSceneBindings {
  public:
    explicit RetailVehicleSceneBindings(RetailColladaAnimatorDatabase &);
    std::shared_ptr<RetailActorSceneAnimator> constructAnimator(const std::string &resource);
    const void *animatorTimeline(RetailActorSceneAnimator &);
    void registerComposition(std::shared_ptr<RetailActorDeformationPipeline>);
    void *rootRecord(RetailActorScene &);

  private:
    RetailColladaAnimatorDatabase &database;
    std::map<const RetailActorScene *, std::weak_ptr<RetailActorDeformationPipeline>> compositions;
};
