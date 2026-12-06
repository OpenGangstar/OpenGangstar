#pragma once

// OG-343: the native owner of the scene manager's render lists (SCENE_MANAGER.md).
//
//   CCustomSceneManager::registerNodeForRendering 0x2d7b99 (vt+0xbc of the game's scene manager,
//     CCustomSceneManager vtable 0x4a71d0 address point +0x10): while isCompiling 0x2d6d99 (+0x3ea)
//     and pass 3, 4 or 6, grab the node and keep it once in +0x3f0; then (always) the base
//   CSceneManager::registerNodeForRendering 0x2196fd: Stats 0x4b61bc [0]++ per accepted call, [0]++ and
//     [1]++ per rejected call (return 0); a jump table on the pass (cmp #6, bhi: any other pass rejects):
//       0 camera      (0x219750) rejected when the node is already listed; SUnsortedNodeEntry +0x160
//       1 light       (0x21978c) SDistanceNodeEntry 0x2173d1 +0x174, no isCulled (OG-391; drawAll never reads or
//                     clears the list)
//       2 sky box     (0x2197bc) SUnsortedNodeEntry +0x19c; no isCulled
//       3 automatic   (0x2197d0) isCulled; a NULL material or a renderer that is not transparent:
//                     SDefaultNodeEntry +0x1b0; else STransparentNodeEntry +0x1c4 (getMaterialRenderer
//                     vt+0x154 of the material type, renderer vt+0xc isTransparent)
//       4 solid       (0x219832) isCulled; SDefaultNodeEntry +0x1b0
//       5 shadow      (0x21985a) isCulled; SUnsortedNodeEntry +0x188
//       6 transparent (0x219724) isCulled; STransparentNodeEntry +0x1c4 whatever the material
//   CSceneManager::isCulled(node) 0x219d2d (vt+0x174): false while culling is disabled (+0x37c byte; the
//     ctor 0x21b16e stores 1; enableCulling 0x2178a5 / disableCulling 0x2178b1), false with no active camera
//     (vt+0xac), false for getAutomaticCulling 0x272a39 other than 1, 2 and 8. OG-381: those three read the node's
//     getTransformedBoundingBox (vt+0x34) and the active camera's getViewFrustum (vt+0x150, its ViewArea):
//       1 (0x219d7a): culled unless tbox.min <= frustum box max and tbox.max >= frustum box min (fcmple x, y, z
//         then fcmpge x, y, z; a NaN compares false);
//       2 (0x219e28): culled unless SViewFrustum::intersects 0x2178cd (GOT +0xc10, retailBatchFrustumIntersects);
//       8 (0x219df2): culled unless SViewFrustum::intersects3 0x219cc1 (GOT +0x3b24, retailBatchFrustumIntersects3).
//   CCustomSceneManager::drawAll 0x2d87a9 (vt+0xc4): see drawAll below.
//
// irr::core::array's push_back clears is_sorted (+0xd; 0x217d02 for STransparentNodeEntry). drawAll clears a
// list by storing used = 0, which keeps is_sorted. Entries store the original's words: the node, the data,
// the SMaterial pointer (RetailBatchMaterial, OG-144's sort type) and, for STransparentNodeEntry 0x217331,
// the camera distance (((dx*dx + dy*dy) + dz*dz) + getCameraOffset, retailTransparentDistance) and the
// node's getRenderingLayer at registration.

#include "retail_batch_grid.h"
#include "retail_scene.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

class RetailActorMaterial;
class RetailMaterialRendererRegistry;
class RetailSceneManager;

enum class RetailSceneRenderPass : std::int32_t {
    camera = 0,      // ESNRP_CAMERA
    light = 1,       // ESNRP_LIGHT
    skyBox = 2,      // ESNRP_SKY_BOX
    automatic = 3,   // ESNRP_AUTOMATIC
    solid = 4,       // ESNRP_SOLID
    shadow = 5,      // ESNRP_SHADOW
    transparent = 6, // ESNRP_TRANSPARENT
    none = 7,        // drawAll's last store (+0x27c = 7)
};

// The ISceneNode calls registration and drawAll make on a registered node.
class RetailSceneRenderNode {
  public:
    virtual ~RetailSceneRenderNode() = default;
    virtual std::int32_t automaticCulling() = 0;         // ISceneNode::getAutomaticCulling 0x272a39 (+0x120)
    virtual RetailBatchVector absoluteTranslation() = 0; // vt+0x38 getAbsoluteTransformation(), words 12..14
    virtual float cameraOffset() = 0;                    // vt+0xe8 getCameraOffset (ISceneNode 0x272ac5: +0x140)
    virtual std::int32_t renderingLayer() = 0;           // vt+0xf0 getRenderingLayer (ISceneNode 0x272ad5: +0x144)
    virtual void render(void *data) = 0;                 // vt+0x1c render(void*)
    // SDefaultNodeEntry::operator< 0x29f205: getRenderVertexCount(data) when both materials are set and equal.
    virtual std::int32_t renderVertexCount(void *data) = 0;
    // OG-381: vt+0x34 getTransformedBoundingBox (isCulled's automatic culling 1, 2 and 8). A node that does not
    // override it has no native bounding box: the call throws.
    virtual RetailBatchBox transformedBoundingBox();
    // OG-391: vt+0x30 getBoundingBox (untransformed), read by SDistanceNodeEntry 0x2173d1 (the light pass). A node that
    // does not override it has no native box: the call throws.
    virtual RetailBatchBox boundingBox();
};

// The scene manager's active camera (+0x22c, CSceneManager::setActiveCamera / getActiveCamera vt+0xac).
class RetailSceneActiveCamera {
  public:
    virtual ~RetailSceneActiveCamera() = default;
    virtual void onRegisterSceneNode(RetailSceneManager &) = 0; // vt+0x10 (drawAll 0x2d8830)
    virtual RetailBatchVector absolutePosition() = 0;           // vt+0xb8 getAbsolutePosition (drawAll 0x2d883e)
    // OG-381: vt+0x150 getViewFrustum (CCameraSceneNode 0x256369: its ViewArea, +0x178), read by isCulled 0x219d2d and
    // CBatchGridSceneNode::OnRegisterSceneNode 0x2da398. A camera that does not override it throws.
    virtual const RetailVisibilityFrustum &viewFrustum();
};

// drawAll's calls outside the lists: the video driver (getVideoDriver vt+0x1c; COpenGLESDriver vtable
// 0x4a5268, address point +0xc), sWindowWidth 0x4b538c and the manager's own OnRegisterSceneNode.
class RetailSceneDrawAllHost {
  public:
    virtual ~RetailSceneDrawAllHost() = default;
    virtual bool hasVideoDriver() = 0;                   // getVideoDriver() != NULL (else drawAll returns)
    virtual void setDepthRange(float zNear, float zFar) = 0; // driver vt+0x1c8 CCommonGLDriver::setDepthRange 0x2c50d9
    virtual void setOption(std::uint32_t option, bool value) = 0; // driver vt+0x1d4 CCommonGLDriver::setOption 0x2c5a51
    // driver vt+0xe0 COpenGLESDriver::drawStencilShadow 0x2d0885(clearStencilBuffer, four SColor corners).
    virtual void drawStencilShadow(bool clearStencilBuffer, std::uint32_t leftUp, std::uint32_t rightUp,
                                   std::uint32_t leftDown, std::uint32_t rightDown) = 0;
    // vt+0x188 CCustomSceneManager::OnRegisterSceneNode 0x2d7a59: the batch grid node (+0x3d8) and then every
    // node of the collectAllNodes list (+0x3ac) in order, each node's vt+0x10.
    virtual void registerSceneNodes(RetailSceneManager &) = 0;
    virtual std::int32_t windowWidth() = 0;              // sWindowWidth (drawAll sorts when > 800)
};

// OG-358: CCustomSceneManager::update 0x2d7179's calls outside the manager: the device's virtual timer and the
// root's OnAnimate.
class RetailSceneUpdateHost {
  public:
    virtual ~RetailSceneUpdateHost() = default;
    virtual std::uint32_t virtualTime() = 0; // irr::os::Timer::getTime 0x1e088c (0x2d71ba; RetailVirtualTimer)
    // The root (the manager's ISceneNode subobject at +4) secondary vtable slot +0x14 (vtable 0x4a73a0 + 0x14 =
    // ISceneNode::OnAnimate 0x273335, not overridden) with the converted time (0x2d71aa..0x2d71b4).
    virtual void animateRoot(std::uint32_t timeMs) = 0;
};

struct RetailSceneUnsortedEntry {    // SUnsortedNodeEntry {node, data}
    RetailSceneRenderNode *node = nullptr;
    void *data = nullptr;
};
// OG-390: an entry's SMaterial is either an SMaterial image (`material`: the batch buffers') or a CMaterial's own
// SMaterial (`actorMaterial`: CMaterial::get 0x2a2625 on an actor node's material, CColladaMeshSceneNode::
// OnRegisterSceneNode 0x2a2b1a / CParticleSystemSceneNode::OnRegisterSceneNode 0x2a6278). At most one is set.
struct RetailSceneDefaultEntry {     // SDefaultNodeEntry {node, data, material}
    RetailSceneRenderNode *node = nullptr;
    void *data = nullptr;
    RetailBatchMaterial *material = nullptr;
    const RetailActorMaterial *actorMaterial = nullptr;
};
// OG-391: SDistanceNodeEntry {node +0, data +4, double distance +8} (16 bytes), the ESNRP_LIGHT list's entry.
struct RetailSceneDistanceEntry {
    RetailSceneRenderNode *node = nullptr;
    void *data = nullptr;
    double distance = 0;
};
// SDistanceNodeEntry::SDistanceNodeEntry(node, cameraPos, data) 0x2173d1: with t the node's absolute translation
// (vt+0x38 words 12..14) and e = box.max - box.min of its getBoundingBox (vt+0x30, read after the translation),
//   distance = (double)(((tx - cx)^2 + (ty - cy)^2) + (tz - cz)^2) + (double)((ex^2 + ey^2) + ez^2) * -0.5
// (__aeabi_fsub / fmul / fadd in that order, __aeabi_f2d of each sum, __aeabi_dmul by -0.5 (literal 0xbfe00000),
// __aeabi_dadd).
double retailDistanceNodeEntryDistance(const RetailBatchVector &translation, const RetailBatchVector &cameraPosition,
                                       const RetailBatchBox &box);

struct RetailSceneTransparentEntry { // STransparentNodeEntry {node, data, distance, layer, material}
    RetailSceneRenderNode *node = nullptr;
    void *data = nullptr;
    float distance = 0;
    std::int32_t layer = 0;
    RetailBatchMaterial *material = nullptr;
    const RetailActorMaterial *actorMaterial = nullptr; // OG-390 (see RetailSceneDefaultEntry)
};

// CCustomSceneManager::drawAll's list sort gate: the solid list (0x2d88dc..0x2d88ee, 0x2d8ae2..0x2d8b0a,
// is_sorted +0x1bd) and the transparent list (0x2d89f6..0x2d8a0c, 0x2d8bc8..0x2d8be8, is_sorted +0x1d1):
// when sWindowWidth > 800 (signed) and is_sorted is clear, a list of more than one entry is heapsorted and
// is_sorted set; one or no entry is left unsorted (is_sorted stays clear).
template <class Sort> bool retailDrawAllSortGate(std::int32_t windowWidth, bool &isSorted, std::size_t used, Sort &&sort) {
    if (!retailDrawAllSorts(windowWidth) || isSorted || used <= 1)
        return false;
    sort();
    isSorted = true;
    return true;
}

// irr::core::heapsort<STransparentNodeEntry> 0x29f149 (operator< 0x29f005, retailHeapsort) over a list whose
// entries `key(entry, index)` maps to their STransparentNodeEntry words (distance, layer, material); the list
// is permuted into the sorted order. Shared by RetailSceneManager::drawAll and CityRender's transparent list
// (vulkan.cpp flushTransparent).
template <class T, class Key> void retailSortTransparentList(std::vector<T> &list, Key &&key) {
    std::vector<RetailTransparentEntry> keys;
    keys.reserve(list.size());
    for (std::size_t k = 0; k < list.size(); ++k) {
        RetailTransparentEntry entry = key(list[k], k);
        entry.id = static_cast<std::uint32_t>(k);
        keys.push_back(entry);
    }
    retailHeapsort(keys);
    std::vector<T> sorted;
    sorted.reserve(keys.size());
    for (const auto &entry : keys)
        sorted.push_back(list[entry.id]);
    list = std::move(sorted);
}

class RetailSceneManager {
  public:
    // The video driver's material renderers pass 3 asks through getMaterialRenderer (CNullDriver
    // 0x2c077d, OG-168's registry); NULL: a pass-3 registration with a material throws.
    explicit RetailSceneManager(const RetailMaterialRendererRegistry *driverRenderers = nullptr)
        : renderers(driverRenderers) {}
    // The registry pass 3 asks (getVideoDriver()->getMaterialRenderer); NULL when none is bound.
    const RetailMaterialRendererRegistry *materialRenderers() const { return renderers; }

    // CSceneManager::setActiveCamera / getActiveCamera (+0x22c).
    void setActiveCamera(RetailSceneActiveCamera *camera) { active = camera; }
    RetailSceneActiveCamera *activeCamera() const { return active; }
    void enableCulling() { culling = true; }   // 0x2178a5
    void disableCulling() { culling = false; } // 0x2178b1
    bool isCullingEnabled() const { return culling; } // 0x2178bd

    bool isCulled(RetailSceneRenderNode &node); // 0x219d2d
    // CCustomSceneManager::registerNodeForRendering 0x2d7b99 -> CSceneManager 0x2196fd. Returns 1 when listed.
    std::uint32_t registerNodeForRendering(RetailSceneRenderNode &node, RetailBatchMaterial *material, void *data,
                                           std::int32_t pass);
    // OG-390: the same call with a CMaterial's SMaterial (an actor node's material, CMaterial::get 0x2a2625). Pass 3
    // reads its type word (RetailActorMaterial::type, SMaterial +4). drawAll's sorts throw when they would compare
    // it: SMaterial::operator< over a CMaterial's SMaterial has no native word image (RetailActorMaterial keeps
    // the decoded material, not the SMaterial words operator< reads).
    std::uint32_t registerNodeForRendering(RetailSceneRenderNode &node, const RetailActorMaterial &material, void *data,
                                           std::int32_t pass);
    // CCustomSceneManager::drawAll 0x2d87a9 (not compiling):
    //   no video driver: return
    //   setDepthRange(0, 0.8); Parameters "drawn" = 0; setOption(0x40, getAttributeAsBool(
    //     "Allow_ZWrite_On_Transparent")) (no code sets that attribute: false)
    //   camera world position (+0x230) = (0, 0, 0); with an active camera: its OnRegisterSceneNode, then
    //     +0x230 = its getAbsolutePosition
    //   this->OnRegisterSceneNode (vt+0x188)
    //   pass 0: render every camera entry, clear
    //   pass 4: the solid sort gate, render every solid entry, "drawn" = its count, clear
    //   setDepthRange(1, 1); pass 2: render every sky box entry, clear; setDepthRange(0, 0.8)
    //   pass 5: render every shadow entry; when the list is not empty, drawStencilShadow(true, ShadowColor x4)
    //     (ShadowColor +0x23c: the ctor's SColor(150, 0, 0, 0), 0x21b006..0x21b018), clear
    //   pass 6: the transparent sort gate, render every transparent entry, clear
    //   clearDeletionList 0x21967c, pass 7
    // Each list is read by index while it renders (an entry registered during the pass is rendered too).
    // The compile branch (isCompiling: the grab drop loop, CleanParents after each render, no sky box pass)
    // is RetailBatchGrid's load-step-4 compile (BATCH_GRID.md) and is not run here.
    void drawAll(RetailSceneDrawAllHost &host);
    // OG-358: CCustomSceneManager::update(float timeMs, bool dontAnimate) 0x2d7179 (vt+0xc8; Application::_Draw
    // 0x2d4fe1 calls it at 0x2d5054 with -123456.0f, false). It overrides CSceneManager::update 0x219b09 and, unlike
    // it, neither rebuilds the collectAllNodes lists nor runs an OnUpdateTime pass:
    //   timeMs == -123456.0f (__aeabi_fcmpeq; a NaN is not equal): Time (+0x380) = ui2f(os::Timer::getTime())
    //   otherwise: Time = Time + timeMs (__aeabi_fadd)
    //   !dontAnimate: the root's OnAnimate(__fixunssfsi(Time))
    void update(float timeMs, bool dontAnimate, RetailSceneUpdateHost &host);

    // ---- state (the original's fields)
    float time() const { return sceneTime; } // +0x380 (the CSceneManager ctor stores 0.0f at 0x21b87c)
    RetailSceneRenderPass currentRenderPass() const { return pass; }      // +0x27c
    const RetailBatchVector &cameraWorldPosition() const { return cameraPosition; } // +0x230
    // +0x230 outside drawAll (the registration entries read it). drawAll writes it itself.
    void setCameraWorldPosition(const RetailBatchVector &position) { cameraPosition = position; }
    std::int32_t drawnAttribute() const { return drawn; }  // Parameters "drawn" (CAttributes +0x250)
    std::uint32_t shadowColor() const { return shadow; }   // +0x23c
    const std::vector<RetailSceneUnsortedEntry> &cameraList() const { return cameras; }     // +0x160
    const std::vector<RetailSceneUnsortedEntry> &skyBoxList() const { return skyBoxes; }    // +0x19c
    const std::vector<RetailSceneUnsortedEntry> &shadowList() const { return shadows; }     // +0x188
    // OG-391: +0x174, the ESNRP_LIGHT list. CCustomSceneManager::drawAll 0x2d87a9 neither renders nor clears it (no
    // reference to +0x174 in 0x2d87a9..0x2d8c40; the base CSceneManager::drawAll's light pass is not run), so every
    // registered light stays, one entry per registration, for the manager's life, as in the original.
    const std::vector<RetailSceneDistanceEntry> &lightList() const { return lights; }
    const std::vector<RetailSceneDefaultEntry> &solidList() const { return solids; }        // +0x1b0
    const std::vector<RetailSceneTransparentEntry> &transparentList() const { return transparents; } // +0x1c4
    bool solidSorted() const { return solidIsSorted; }             // +0x1bd
    bool transparentSorted() const { return transparentIsSorted; } // +0x1d1
    // (anonymous namespace)::Stats 0x4b61bc: [0] every registration call, [1] the rejected ones.
    std::uint32_t registrationCalls() const { return stats[0]; }
    std::uint32_t rejectedRegistrations() const { return stats[1]; }

  private:
    template <class Entry> void renderList(std::vector<Entry> &list);
    std::uint32_t registerEntry(RetailSceneRenderNode &node, RetailBatchMaterial *material,
                                const RetailActorMaterial *actorMaterial, void *data, std::int32_t pass);

    const RetailMaterialRendererRegistry *renderers = nullptr;
    RetailSceneActiveCamera *active = nullptr;
    bool culling = true;                       // +0x37c (ctor 0x21b16e)
    RetailSceneRenderPass pass = RetailSceneRenderPass::none; // ctor 0x21b044: 7
    RetailBatchVector cameraPosition{0, 0, 0};
    std::int32_t drawn = 0;
    std::uint32_t shadow = 0x96000000u;        // SColor(150, 0, 0, 0)
    std::vector<RetailSceneUnsortedEntry> cameras, skyBoxes, shadows;
    std::vector<RetailSceneDistanceEntry> lights; // OG-391: +0x174
    std::vector<RetailSceneDefaultEntry> solids;
    std::vector<RetailSceneTransparentEntry> transparents;
    bool solidIsSorted = true, transparentIsSorted = true; // irr::core::array ctor: is_sorted = true
    std::uint32_t stats[2]{0, 0};
    float sceneTime = 0.0f;                    // +0x380
};

// ---------------------------------------------------------------- irr::scene::CLightSceneNode (OG-391)
// The light node words OnRegisterSceneNode 0x259335 and doLightRecalc 0x259150 read and write. collada::
// CLightSceneNode (vtable 0x49c0b0, address point +0x1c) keeps both: vt+0x10 0x259335, vt+0x1c render 0x2596e1,
// vt+0x30 getBoundingBox 0x258c55 (&BBox), vt+0x38 getAbsoluteTransformation 0x272875, vt+0xb8 getAbsolutePosition
// 0x273b3d. LightData.Type is irr::video::E_LIGHT_TYPE: 0 point, 1 spot, 2 directional.
struct RetailLightSceneNodeState {
    bool visible = true;                    // +0x12c (IsVisible)
    std::int32_t automaticCulling = 1;      // +0x120 (the ISceneNode ctor's EAC_BOX)
    std::int32_t type = 0;                  // +0x1f0 LightData.Type
    float radius = 0;                       // +0x184 LightData.Radius
    RetailBatchVector position{0, 0, 0};    // +0x1d8 LightData.Position
    RetailBatchVector direction{0, 0, 0};   // +0x1e4 LightData.Direction
    RetailBatchBox box;                     // +0x1f8 BBox (MinEdge; MaxEdge at +0x204)
    // +0x194: doLightRecalc's memcpy(+0x194, &getAbsoluteTransformation(), 0x41): the 64 matrix bytes and the matrix's
    // definitelyIdentity byte. Unset before the first doLightRecalc.
    std::optional<RetailSceneMatrix> recalcTransform;
    bool recalcIdentity = false;
};
// CLightSceneNode::doLightRecalc 0x259150 over the node's absolute transformation (+0x24; `identity` its
// definitelyIdentity byte):
//   +0x194 = the 0x41 bytes of the absolute transformation (0x259170);
//   type 1 or 2 (0x25917e `subs #1; cmp #1; bls`): Direction = (0, 0, 1) (0x2591ce..0x2591ee), rotated by the absolute
//     matrix (x' = (x*m0 + y*m4) + z*m8, y' = (x*m1 + y*m5) + z*m9, z' = (x*m2 + y*m6) + z*m10; fmul / fadd), then
//     vector3d::normalize 0x20a2d1 (GOT +0x2278);
//   type 0 or 1 (0x2592b0): r = (Radius * Radius) * 0.5; BBox.MaxEdge = (r, r, r), BBox.MinEdge = r with 0x80000000
//     added (0x2592d8); setAutomaticCulling(EAC_BOX) (0x2592ee); Position = getAbsolutePosition() (vt+0xb8, 0x2592fc:
//     the absolute translation);
//   type 2 (0x25919e): BBox = 0 (MaxEdge, then MinEdge), setAutomaticCulling(EAC_OFF) (0x2591c8);
//   any other type: the +0x194 copy only.
void retailDoLightRecalc(RetailLightSceneNodeState &light, const RetailSceneMatrix &absolute, bool identity);
// CLightSceneNode::OnRegisterSceneNode 0x259335: doLightRecalc (0x25933a); when +0x12c is set, the node's SceneManager
// (+0x118) vt+0xbc registerNodeForRendering(this, NULL, NULL, ESNRP_LIGHT) (0x25935e); then ISceneNode::
// OnRegisterSceneNode 0x272871 (`bx lr`). `node` is the light as the manager's registered node. Returns the
// registration's result (0 when hidden: no call).
std::uint32_t retailLightOnRegisterSceneNode(RetailLightSceneNodeState &light, const RetailSceneMatrix &absolute,
                                             bool identity, RetailSceneManager &manager, RetailSceneRenderNode &node);
