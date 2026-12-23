#pragma once

// OG-172: the RetailActorScene render accessor for the Vulkan city pipelines (ACTOR_RENDERING.md).
//
// It turns one live RetailActorScene (the canonical NPC/vehicle/player scene graph) into the
// exact inputs vulkan.cpp's existing city draw consumes: world-space CityVertex streams,
// 32-bit indices and CitySurface records (material type, texture binding, resolved material
// state, scene-node transparent-sort metadata). vulkan.cpp draws them through its existing
// city.materialPipelines and queueSurface/emitSurface/flushTransparent; there is no second
// renderer and no second pipeline set.
//
// Original contract (libsanangeles.so):
//   CSceneManager::collectAllNodes 0x219535: a flat preorder list of every node (no visibility
//     test) except types emty, dmmy, daen and smgr. collectAllNodes() 0x219a89 rebuilds it only
//     while the manager's +0x3d4 byte is set; CSceneManager::OnRegisterSceneNode 0x219ac5 /
//     CCustomSceneManager 0x2d7a59 call each listed node's vt+0x10 in order. ISceneNode's own
//     OnRegisterSceneNode 0x272871 is `bx lr`: registration never recurses.
//   CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09: for a mesh node with hierarchical
//     visibility (+0x12c) that is not culled, per mesh buffer i: buffer byte9 = 1, mesh
//     onPrepareBufferForRendering(0, driver, i); when that returned 4 or 16 the buffer registers
//     (data i+1) in pass 6 or 4 from the node's per-buffer byte +0x174[i]. onMaterialChanged
//     0x2a2dd9 fills that byte from the renderer's isTransparent() for the material type (a
//     NULL renderer: 0), and registration first refreshes it while the dirty byte +0x155 is set
//     (refreshRetailActorMaterialPasses, retail_actor_material.h). Result 5 calls mesh
//     vt+0xc (unported: throws); other results do not register. The collada skin node class
//     (irr::collada::CSkinnedMeshSceneNode) does not override it. The step-0 preparation is what
//     evaluates the CarFactory eager morph (CCarMorphingMesh gate).
//   CColladaMeshSceneNode::render 0x2a2f5d (OG-397: retailColladaMeshRender, the one owner): database-path filter (the
//     `emty` type returns), getVideoDriver (NULL returns), setTransform(WORLD, AbsoluteTransformation),
//     getMeshBuffer(data-1) (NULL returns), material = ReadOnlyMaterials (+0x154, ctor 0x2a2c30 stores 0) ? buffer
//     material : node CMaterial::get, setMaterial, drawMeshBuffer.
//   irr::collada::CSkinnedMeshSceneNode::render 0x2b26c9 (OG-402: retailSkinnedMeshRender, the one owner): when the
//     skin mesh's skinning byte37 or process byte36 is set: setTransform(WORLD, IdentityMatrix) (the software-skinned
//     stream already carries the joint absolute matrices, root included); else getType != 2 or bind-shape byte +0x26:
//     setTransform(WORLD, AbsoluteTransformation); else AbsoluteTransformation * the SSkin bind shape. When skinning
//     is enabled and the process buffers are absent: onPrepareBufferForRendering(1, driver, data-1) and, when that
//     returned flag 4, releaseProcessBuffer after the draw. Material selection as above.
//   CCustomSceneManager::drawAll 0x2d87a9: the solid list, then the transparent list, sorted only
//     when sWindowWidth > 800 (vulkan.cpp flushTransparent, BATCH_GRID.md "drawAll list sorts").
//
// OG-390: registration is retailActorOnRegisterSceneNode (below) onto this call's own RetailSceneManager, built over
// `registry` with no active camera, so its isCulled is false (getActiveCamera vt+0xac NULL) and every root has
// +0x1d8 == 1;
// the render phase walks that manager's solid list, then its transparent list (drawAll's order) and runs each
// entry's render(data). The list is the registration with nothing culled; vulkan.cpp's existing city path also
// draws actors unculled. The session's drawAll registers the same nodes through the same function (SCENE_MANAGER.md).
// The port collects the scene's nodes on every call, which equals the original snapshot when
// the manager recollected since the scene's last structural change. The original keeps its
// snapshot until +0x3d4 is set again, so a node added after the last collectAllNodes does not
// register until then; that manager byte is not modelled (RetailActorScene's graph changes after
// construction only by RetailActorGraph subtree extraction and nested scene edges, SCENE_GRAPH.md).
// A scene nested under one of this scene's nodes (ISceneNode::addChild 0x273479) is collected with
// it, as the original preorder does; a nested skin node needs its own scene's deformation pipeline
// and throws here (the pipeline argument is this scene's).
// OG-234: the pass is the node's +0x174 cache (RetailActorMaterialPasses), refreshed by
// onMaterialChanged 0x2a2dd9 at registration while +0x155 is set (construction, and every
// notifyMaterialChanged of GS3DStuff::SetMaterialType 0x2dc0a5). The surface's material renderer
// is the live type (RetailActorMaterial::type, the one SMaterial +4 word).
// Unported branches throw: an ordinary mesh node over a morph resource, a material type whose registered renderer has
// no city Vulkan path, a skin node with no RetailActorDeformationPipeline and ReadOnlyMaterials (+0x154). OG-402: the skin's 0x2b27ca transform branches (skinning disabled, no process buffers) are ported.

#include "city_view.h"
#include "retail_material_renderer.h"
#include "retail_scene_manager.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class RetailActorMaterial;
class RetailActorScene;
class RetailActorSceneNode;
class RetailActorDeformationPipeline;
class RetailDeformationView;
struct RetailParticleVertex;
struct RetailActorMaterialPasses;

// OG-399: one CColladaMeshSceneNode (an actor scene's mesh / skin node or a city graph mesh node) as
// CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 and onMaterialChanged 0x2a2dd9 read and write it, together with
// its SceneManager (+0x118). retailColladaMeshOnRegisterSceneNode is the ONE implementation of 0x2a2a09: the actor
// nodes (retailActorOnRegisterSceneNode) and the city mesh nodes (world_host_boundary.cpp) both reach it through this
// interface; there is no second registration model.
class RetailColladaMeshRegistration {
  public:
    virtual ~RetailColladaMeshRegistration() = default;
    virtual bool isVisible() = 0; // +0x12c IsVisible (0x2a2a1a)
    virtual bool hasMesh() = 0;   // +0x14c != NULL (0x2a2a2c)
    // +0x155 (changed), +0x174 (pass bytes), +0x158 / +0x15c (counts): the node's pass cache.
    virtual RetailActorMaterialPasses &materialPasses() = 0;
    // onMaterialChanged 0x2a2dd9's reads: the CMaterial count (+0x168) and CMaterial::get(+0x160[i])'s SMaterial +4.
    virtual std::size_t materialCount() = 0;
    virtual std::uint32_t materialType(std::size_t material) = 0;
    virtual bool hasVideoDriver() = 0; // SceneManager vt+0x1c getVideoDriver() != NULL (0x2a2a44)
    virtual const RetailMaterialRendererRegistry &materialRenderers() = 0; // the driver's getMaterialRenderer (vt+0x154)
    virtual bool isCulled() = 0;                  // SceneManager vt+0x174 isCulled(this) (0x2a2a5a)
    virtual std::size_t meshBufferCount() = 0;    // mesh vt+0 getMeshBufferCount
    virtual void setMeshBufferByte9(std::size_t buffer, std::uint8_t value) = 0; // mesh vt+4 / node vt+0x118, +9
    // +0x120 (getAutomaticCulling 0x272a39); nullopt: the construction value is not modelled (throws at 0x2a2aa0).
    virtual std::optional<std::int32_t> automaticCulling() = 0;
    virtual void setAutomaticCulling(std::int32_t value) = 0;
    // The mesh's vt+0x2c onPrepareBufferForRendering(0, driver, buffer) (0x2a2ad6).
    virtual std::uint32_t prepareBuffer(std::size_t buffer) = 0;
    // SceneManager vt+0xbc registerNodeForRendering(this, CMaterial::get(+0x160[buffer]) (0x2a2b1a), buffer + 1, pass)
    // (0x2a2b48). `prepared` is native only: the step-0 result that led to the call.
    virtual std::uint32_t registerBuffer(std::size_t buffer, std::int32_t pass, std::uint32_t prepared) = 0;
};
// CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 (see RetailActorRegistrationHost below for the walk). While
// +0x155 is set it runs onMaterialChanged 0x2a2dd9 (retailColladaMeshOnMaterialChanged, retail_actor_material.h).
void retailColladaMeshOnRegisterSceneNode(RetailColladaMeshRegistration &);

// OG-397: one CColladaMeshSceneNode (an actor scene's 'daem' / 'emty' mesh node or a city graph mesh node) as
// CColladaMeshSceneNode::render 0x2a2f5d reads it, with its SceneManager's video driver. retailColladaMeshRender is the
// ONE implementation of 0x2a2f5d: the session's city mesh nodes (world_host_boundary.cpp), the session's actor mesh
// nodes and the switch-off draw list (retailActorSceneNodeRender below) all reach it through this interface.
class RetailColladaMeshRender {
  public:
    virtual ~RetailColladaMeshRender() = default;
    virtual bool hasMesh() = 0; // +0x14c != NULL (0x2a2f68 reads it before any test: NULL faults at 0x2a2f6e)
    // 0x2a2f6e..0x2a2fda: strstr of the mesh's database path (+0x14c -> +8 -> +0x10) against car_light, light_park,
    // light_street, stage_light and sign, in that order (getType 0x2a27b1's 'emty' strings).
    virtual bool databasePathFiltered() = 0;
    virtual bool hasVideoDriver() = 0;    // SceneManager (+0x118) vt+0x1c getVideoDriver() != NULL (0x2a2fe6)
    virtual void setWorldTransform() = 0; // driver vt+0x3c setTransform(ETS_WORLD, this + 0x24) (0x2a3004)
    // mesh vt+4 getMeshBuffer(data - 1) != NULL (0x2a3014; CColladaMesh::getMeshBuffer 0x2a0e81 indexes its array
    // unchecked).
    virtual bool hasMeshBuffer(std::size_t buffer) = 0;
    virtual bool readOnlyMaterials() = 0; // +0x154 (0x2a3020; the ctor's 0, 0x2a2c30)
    // driver vt+0x44 setMaterial (0x2a3034): the buffer's getMaterial (vt+0x10, 0x2a302a) when `bufferMaterial`
    // (ReadOnlyMaterials), else CMaterial::get(+0x160[buffer]) (GOT +0x1170, 0x2a3054).
    virtual void setMaterial(std::size_t buffer, bool bufferMaterial) = 0;
    virtual void drawMeshBuffer(std::size_t buffer) = 0; // driver vt+0xe4 drawMeshBuffer(getMeshBuffer's) (0x2a3040)
};
// CColladaMeshSceneNode::render 0x2a2f5d with drawAll's `data` (mesh buffer data - 1). og397_collada_mesh_render.py
// runs the original under unicorn (tests/retail_actor_scene_draw.cpp colladaMeshRenderOracle replays its rows).
void retailColladaMeshRender(RetailColladaMeshRender &, void *data);

// OG-402: one irr::collada::CSkinnedMeshSceneNode (an actor scene's 'daes' skin node) as CSkinnedMeshSceneNode::render
// 0x2b26c9 reads it, with its SceneManager's video driver and its +0x14c CColladaSkinnedMesh. retailSkinnedMeshRender is
// the ONE implementation of 0x2b26c9: the session's actor skin nodes and the switch-off draw list both reach it through
// retailActorSceneNodeRender.
class RetailSkinnedMeshRender {
  public:
    virtual ~RetailSkinnedMeshRender() = default;
    virtual bool hasVideoDriver() = 0;          // SceneManager (+0x118) vt+0x1c getVideoDriver (0x2b26e4, called first)
    virtual bool hasMesh() = 0;                 // +0x14c != NULL (0x2b26ee)
    virtual bool skinningEnabled() = 0;         // mesh byte +0x25 (0x2b26fc, re-read at 0x2b2722)
    virtual bool processBuffersPresent() = 0;   // mesh byte +0x24 (0x2b2704, re-read at 0x2b272a)
    virtual std::int32_t meshType() = 0;        // mesh vt+0x24 getType (0x2b27cc; CColladaSkinnedMesh 0x2b0de5: 2)
    virtual bool bindShapeIdentity() = 0;       // mesh byte +0x26 (0x2b27d8; the ctor's isIdentity, 0x2b18f4)
    // driver vt+0x3c setTransform(ETS_WORLD 1, ...): irr::core::IdentityMatrix (GOT +0x1fd4, 0x2b2718), this + 0x24
    // (0x2b27ea), or operator*(+0x24, SSkin (+0x70) + 4) 0x2b12e9 (GOT +0x468c, 0x2b2806) in a stack CMatrix4 (0x2b280e).
    virtual void setIdentityWorldTransform() = 0;
    virtual void setNodeWorldTransform() = 0;
    virtual void setBindShapeWorldTransform() = 0;
    // mesh vt+4 getMeshBuffer(data - 1) != NULL (0x2b2740; CColladaSkinnedMesh::getMeshBuffer 0x2b0e0d indexes its
    // SBuffer array unchecked).
    virtual bool hasMeshBuffer(std::size_t buffer) = 0;
    // mesh vt+0x2c onPrepareBufferForRendering(1, driver, data - 1) (0x2b27c0).
    virtual std::uint32_t prepareBuffer(std::size_t buffer) = 0;
    virtual bool readOnlyMaterials() = 0; // +0x154 (0x2b2750; the CColladaMeshSceneNode ctor's 0, 0x2a2c30)
    // driver vt+0x44 setMaterial (0x2b2766): the buffer's getMaterial (vt+0x10, 0x2b275c) when `bufferMaterial`, else
    // CMaterial::get(+0x160[buffer]) (GOT +0x1170, 0x2b27aa).
    virtual void setMaterial(std::size_t buffer, bool bufferMaterial) = 0;
    virtual void drawMeshBuffer(std::size_t buffer) = 0;        // driver vt+0xe4 drawMeshBuffer (0x2b2772)
    virtual void releaseProcessBuffer(std::size_t buffer) = 0;  // mesh vt+0x30 releaseProcessBuffer(driver, data - 1)
};
// irr::collada::CSkinnedMeshSceneNode::render 0x2b26c9 with drawAll's `data` (mesh buffer data - 1).
// og402_skinned_mesh_render.py runs the original under unicorn (tests/retail_actor_scene_draw.cpp
// skinnedMeshRenderOracle replays its rows).
void retailSkinnedMeshRender(RetailSkinnedMeshRender &, void *data);

// OG-397: the video driver an actor mesh node's render 0x2a2f5d draws into: the session's application driver (its
// records, world_host_boundary.cpp) or the switch-off draw list (its CityVertex streams). setTransform receives the
// node's +0x24 (absolute()), setMaterial CMaterial::get(+0x160[buffer]) (the node's materialOwner(buffer)), and
// drawMeshBuffer the mesh buffer getMeshBuffer(data - 1) answered, drawn under the last two.
// OG-402: a skin node's render 0x2b26c9 makes the same three driver calls (setTransform vt+0x3c, setMaterial vt+0x44,
// drawMeshBuffer vt+0xe4); its drawMeshBuffer receives the CColladaSkinnedMesh's buffer (the CMeshBufferProxy over the
// skin's current process streams, RetailDeformationView) and goes to drawSkinMeshBuffer.
class RetailActorMeshDriver {
  public:
    virtual ~RetailActorMeshDriver() = default;
    virtual void setTransform(const RetailSceneMatrix &world) = 0;           // vt+0x3c (ETS_WORLD)
    virtual void setMaterial(const RetailActorMaterial &material) = 0;      // vt+0x44
    virtual void drawMeshBuffer(RetailActorSceneNode &node, std::size_t buffer) = 0; // vt+0xe4
    // OG-402: vt+0xe4 on a skin's mesh buffer `buffer`: `view` is the proxy's current streams at the call. `prepared` is
    // native only: render's onPrepareBufferForRendering(1) result (0: not called).
    virtual void drawSkinMeshBuffer(RetailActorSceneNode &node, std::size_t buffer, const RetailDeformationView &view,
                                    std::uint32_t prepared) = 0;
    // OG-402: the skin node's +0x14c owner: its scene's live RetailActorDeformationPipeline (retailActorNodeDeformation
    // for the session; the switch-off list's own argument).
    virtual const RetailActorDeformationPipeline &deformation(RetailActorSceneNode &node) = 0;
    // OG-663: a 'daep' node's render 0x2ab179 makes setTransform(WORLD, identity) and setMaterial(getMaterial(0)), and,
    // with particles, one drawVertexPrimitiveList (vt+0xa8, 0x2ab2a0). A driver that does not override the two below
    // cannot draw a particle node: they throw a std::logic_error that names the node.
    // The SceneManager's active camera (vt+0xac): the view matrix its frustum holds (vt+0x150 + 0x84), nullopt without
    // a camera (0x2ab2ea: the identity).
    virtual std::optional<RetailSceneMatrix> activeCameraView(const RetailActorSceneNode &node);
    // The draw's arguments under the last setTransform and setMaterial: getRenderData's 4N vertices and 6N 16-bit
    // indices (EPT_TRIANGLES, 2N primitives).
    virtual void drawParticles(RetailActorSceneNode &node, std::vector<RetailParticleVertex> vertices,
                               std::vector<std::uint16_t> indices);
};
// render vt+0x1c of an actor node a drawAll lists: an ordinary 'daem' (or 'emty' over a mesh) node runs
// retailColladaMeshRender into `driver`; a 'daes' skin node (OG-402) runs retailSkinnedMeshRender into `driver`; a 'daep'
// node (OG-663) runs collada::CParticleSystemSceneNode::render 0x2ab179 into `driver`.
void retailActorSceneNodeRender(RetailActorSceneNode &, void *data, RetailActorMeshDriver &driver);
// OG-402: the live deformation composition of the scene an actor node belongs to: the nearest root above it (or the node
// itself) whose rootScene() is set; NULL when that scene has none.
std::shared_ptr<RetailActorDeformationPipeline> retailActorNodeDeformation(const RetailActorSceneNode &);

// OG-390: the ONE owner of an actor node's own OnRegisterSceneNode (vt+0x10), for both the session's scene manager
// (CCustomSceneManager::OnRegisterSceneNode 0x2d7a59 over GS3DStuff's renderable list, world_host_boundary.cpp) and
// the switch-off draw list below (its own RetailSceneManager: the registrations land in a scene manager's lists in
// both, not in private lists). Per class (the vtable's vt+0x10):
//   mesh / skin ('daem', 'emty' over a mesh, 'daes'; collada::CSkinnedMeshSceneNode, CModularSkinnedMeshSceneNode
//     and CustomSkinnedMeshSceneNode do not override it): CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09:
//       IsVisible (+0x12c) clear or no mesh (+0x14c): return (0x2a2a26, 0x2a2a30), no ISceneNode call
//       +0x155 set: onMaterialChanged (vt+0xf4, 0x2a2dd9) refills the +0x174 pass bytes, +0x155 = 0 (0x2a2b68..0x2a2b72)
//       SceneManager (+0x118) getVideoDriver (vt+0x1c) NULL: return (0x2a2a4c)
//       SceneManager isCulled(this) (vt+0x174, 0x2a2a5a) true: buffers 1 .. count-1 (from 1, not 0: 0x2a2a6e) get
//         byte9 = 0; ISceneNode::OnRegisterSceneNode 0x272871; return
//       otherwise +0x120 is saved and set to isCulled's 0 (0x2a2aa0..0x2a2aa6) for the registrations, then per buffer
//         i (getMeshBuffer, node vt+0x118; NULL skipped): byte9 = 1; the material (ReadOnlyMaterials +0x154 is the
//         ctor's 0 (0x2a2c30): CMaterial::get(+0x160[i]) 0x2a2b1a); the mesh's onPrepareBufferForRendering(0,
//         driver, i) (vt+0x2c, 0x2a2ad6: a plain IColladaMesh returns 16, 0x2b2e11; a skin's is the deformation
//         pipeline's step 0); 4 or 16: registerNodeForRendering(this, material, i + 1, +0x174[i] ? 6 : 4)
//         (SceneManager vt+0xbc, 0x2a2b48); 5: mesh vt+0xc (0x2a2b7c, unported: throws); then +0x120 restored
//         (0x2a2b5a) and ISceneNode::OnRegisterSceneNode 0x272871.
//   particle ('daep'): collada::CParticleSystemSceneNode::OnRegisterSceneNode 0x2a6261:
//     registerNodeForRendering(this, getMaterial(0) (vt+0x94), 0, ESNRP_TRANSPARENT) with no visibility, driver or
//     cull test of its own (the pass-6 case's isCulled is the manager's).
//   root ('daer', also CustomBillboardSceneNode): CRootSceneNode::OnRegisterSceneNode 0x29c495: +0x1d8 is 1 from the
//     ctor (0x29d1ba; the billboard ctor 0x2f7af2), so ISceneNode::OnRegisterSceneNode 0x272871 alone (the +0x1d8 == 0
//     branch's box test and OnAnimate(+0x1dc) never run). It does NOT recurse into children.
//   container 'daen' (collada::CSceneNode vtable 0x4a06a8), force 'daef' and a mesh-less 'emty' (CEmptySceneNode):
//     ISceneNode::OnRegisterSceneNode 0x272871 (`bx lr`).
//   light 'lght': CLightSceneNode::OnRegisterSceneNode 0x259335 throws (doLightRecalc 0x259150, ESNRP_LIGHT).
class RetailActorRegistrationHost {
  public:
    virtual ~RetailActorRegistrationHost() = default;
    virtual bool hasVideoDriver() = 0;                // SceneManager (+0x118) vt+0x1c getVideoDriver() != NULL
    virtual bool isCulled(RetailActorSceneNode &) = 0; // SceneManager vt+0x174 CSceneManager::isCulled 0x219d2d
    // The driver's getMaterialRenderer (vt+0x154), read by onMaterialChanged 0x2a2dd9 while +0x155 is set.
    virtual const RetailMaterialRendererRegistry &materialRenderers() = 0;
    // SceneManager vt+0xbc registerNodeForRendering(this, material, (void*)data, pass): material is CMaterial::get's
    // SMaterial (the node's material), data i + 1 (mesh buffer i) or 0 (particle). `prepared` is native only: the
    // step-0 onPrepareBufferForRendering result that led to the call (0 for a particle node).
    virtual std::uint32_t registerNodeForRendering(RetailActorSceneNode &, const RetailActorMaterial &material,
                                                   std::size_t data, std::int32_t pass, std::uint32_t prepared) = 0;
    // The skin mesh's vt+0x2c onPrepareBufferForRendering owner: the node's scene's deformation composition.
    virtual const RetailActorDeformationPipeline &deformation(RetailActorSceneNode &) = 0;
};
void retailActorOnRegisterSceneNode(RetailActorSceneNode &, RetailActorRegistrationHost &);

// OG-390: the ISceneNode calls the scene manager makes on a registered actor node (RetailSceneManager's entries point
// at it). render(data) belongs to a bound Renderer: the switch-off draw list's, or the session's (OG-397:
// retailActorSceneNodeRender into the application driver's records). A node with none throws.
class RetailActorSceneRenderNode final : public RetailSceneRenderNode {
  public:
    class Renderer {
      public:
        virtual ~Renderer() = default;
        virtual void render(RetailActorSceneNode &, void *data) = 0;
    };
    explicit RetailActorSceneRenderNode(RetailActorSceneNode &node, Renderer *renderer = nullptr)
        : actor(&node), drawer(renderer) {}
    RetailActorSceneNode &node() const { return *actor; }
    std::int32_t automaticCulling() override;          // getAutomaticCulling 0x272a39 (+0x120)
    RetailBatchVector absoluteTranslation() override;  // AbsoluteTransformation words 12..14
    float cameraOffset() override { return 0.f; }      // +0x140: the ISceneNode ctor's 0.0 (0x27436c; nothing sets it)
    std::int32_t renderingLayer() override;            // getRenderingLayer (+0x144)
    void render(void *data) override;
    std::int32_t renderVertexCount(void *data) override; // CColladaMeshSceneNode::getRenderVertexCount 0x2a26cd
    RetailBatchBox transformedBoundingBox() override;  // vt+0x34 (RetailActorSceneNode::transformedBoundingBox)

  private:
    RetailActorSceneNode *actor;
    Renderer *drawer;
};

struct RetailActorDrawList {
    std::vector<CityVertex> vertices;
    std::vector<uint32_t> indices; // Relative to vertices; the caller adds its own base.
    // drawAll order: every solid registration, then every transparent one, each in registration
    // order. vulkan.cpp's queueSurface splits them the same way and sorts when width > 800.
    std::vector<CitySurface> surfaces;
    struct Registration {
        const RetailActorSceneNode* node; // Borrowed from the scene.
        std::size_t buffer;               // Mesh buffer (render data - 1).
        bool worldIdentity;               // Skin path: setTransform(WORLD, IdentityMatrix).
        uint32_t registerFlags;           // OnRegisterSceneNode onPrepareBufferForRendering(0): 4 or 16.
        uint32_t prepareFlags;            // render onPrepareBufferForRendering(1) result (0: not called).
        // This draw's vertex block: vertices[vertexBase, vertexBase + (sourceEnd - sourceFirst))
        // are the mesh's current-stream vertices [sourceFirst, sourceEnd).
        uint32_t vertexBase;
        std::size_t sourceFirst, sourceEnd;
        // OG-234: the drawAll list this registration joined: the mesh node's +0x174[buffer] pass
        // cache (pass 6) or not (pass 4); always true for a particle node (pass 6). The cache can
        // differ from the surface's live material type (MATERIAL_RENDERERS.md "Material type
        // setter"); vulkan.cpp queues the surface into this list.
        bool transparentList;
        // A particle node's registration: buffer 0, worldIdentity, both flags 0, and the
        // getRenderData vertices [0, 4N) as its source range.
    };
    std::vector<Registration> registrations; // Parallel to surfaces.
};

// Registers and renders every effectively visible mesh node of `scene` in original traversal
// order. Skin nodes need `deformation` (the scene's one active composition); material types are
// selected through `registry` and must have the city Vulkan path. Mutates the scene exactly as
// the original render does (skin process preparation/release).
RetailActorDrawList retailActorSceneDrawList(RetailActorScene& scene,
                                             const RetailActorDeformationPipeline* deformation,
                                             const RetailMaterialRendererRegistry& registry);

// OG-490: the three-argument list with the collected 'lght' nodes left out of the registration walk and appended to
// `lights` (in collection order) instead of throwing. CLightSceneNode::OnRegisterSceneNode 0x259335 registers no
// drawable (ESNRP_LIGHT: render 0x2596e1 adds the driver's dynamic light), so the surfaces are the original's; what
// is lost is the dynamic light's contribution to lit materials drawn after it. The caller names that open item for
// each node returned.
RetailActorDrawList retailActorSceneDrawListWithoutLights(RetailActorScene& scene,
                                                          const RetailActorDeformationPipeline* deformation,
                                                          const RetailMaterialRendererRegistry& registry,
                                                          std::vector<const RetailActorSceneNode*>& lights);

// OG-286c: the drawMeshBuffer conversion the switch-off list above and the switch-on 3D frame (vulkan.cpp
// SessionFrameRenderer, over the session driver's RetailVideoDriverMeshDraw records) share: one actor driver draw as
// world-space CityVertex streams, u32 indices (relative to `list.vertices`) and one CitySurface, appended to `list`.
// retailActorDrawListMesh is CColladaMeshSceneNode::render 0x2a2f5d's drawMeshBuffer (0x2a3040) of the node's current
// resource streams under setTransform(ETS_WORLD, `world`) and setMaterial(`material`); retailActorDrawListSkin is
// irr::collada::CSkinnedMeshSceneNode::render 0x2b26c9's drawMeshBuffer (0x2b2772) of the skin's CMeshBufferProxy
// (`view`, its current process streams at the call). The surface's material is selected through `registry` (the
// driver's getMaterialRenderer) and must have the city Vulkan path. The registration row appended with each surface
// carries the defaults (solid list, flags 0): the switch-on frame submits in the driver's call order and reads none.
void retailActorDrawListMesh(RetailActorDrawList &list, const RetailMaterialRendererRegistry &registry,
                             const RetailActorSceneNode &node, std::size_t buffer, const RetailSceneMatrix &world,
                             const RetailActorMaterial &material);
void retailActorDrawListSkin(RetailActorDrawList &list, const RetailMaterialRendererRegistry &registry,
                             const RetailActorSceneNode &node, std::size_t buffer, const RetailDeformationView &view,
                             const RetailSceneMatrix &world, const RetailActorMaterial &material);
// OG-663: the same for collada::CParticleSystemSceneNode::render 0x2ab179's drawVertexPrimitiveList: getRenderData's
// `vertices` and `indices` (world space already: its setTransform(ETS_WORLD) is the identity) under setMaterial(`material`).
void retailActorDrawListParticles(RetailActorDrawList &list, const RetailMaterialRendererRegistry &registry,
                                  const RetailActorSceneNode &node, const std::vector<RetailParticleVertex> &vertices,
                                  const std::vector<std::uint16_t> &indices, const RetailActorMaterial &material);

// OG-231: the same list with the scene manager's active camera for collada::CParticleSystemSceneNode
// (render 0x2ab179 copies the camera's view matrix (+0x84 of vt+0x150's result) to the
// PRenderDataBillboardModel, or the identity matrix when there is no active camera: nullopt).
// The three-argument form throws when a particle node has particles to draw.
//   OnRegisterSceneNode 0x2a6261: every collected particle node, with no visibility test,
//     registerNodeForRendering(this, getMaterial(0), 0, pass 6); CSceneManager's pass-6 case
//     0x219724 (after isCulled, the caller's) always appends to the transparent list (+0x1c4),
//     whatever the material type.
//   render: setTransform(WORLD, identity), setMaterial(getMaterial(0)), and for N > 0 particles
//     drawVertexPrimitiveList of getRenderData's 4N vertices / 6N indices (2N triangles).
//   Collected 'daer' CustomBillboardSceneNode and 'daef' force nodes register nothing (CRootSceneNode
//   0x29c495 with +0x1d8 == 1, ISceneNode 0x272871). A 'lght' node throws: CLightSceneNode's
//   OnRegisterSceneNode 0x259335 (doLightRecalc, ESNRP_LIGHT) and render 0x2596e1 (the driver's
//   dynamic light) have no port or city Vulkan path.
RetailActorDrawList retailActorSceneDrawList(RetailActorScene& scene,
                                             const RetailActorDeformationPipeline* deformation,
                                             const RetailMaterialRendererRegistry& registry,
                                             const std::optional<std::array<float, 16>>& activeCameraView);
