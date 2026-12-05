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
//   CColladaMeshSceneNode::render 0x2a2f5d: database-path filter (the `emty` type returns),
//     setTransform(WORLD, AbsoluteTransformation), getMeshBuffer(data-1), material =
//     ReadOnlyMaterials (+0x154, ctor 0x2a2c30 stores 0) ? buffer material : node CMaterial::get,
//     setMaterial, drawMeshBuffer.
//   irr::collada::CSkinnedMeshSceneNode::render 0x2b26c9: when the skin mesh's skinning byte37 or
//     process byte36 is set: setTransform(WORLD, IdentityMatrix) (the software-skinned stream
//     already carries the joint absolute matrices, root included). When skinning is enabled and
//     the process buffers are absent: onPrepareBufferForRendering(1, driver, data-1) and, when that
//     returned flag 4, releaseProcessBuffer after the draw. Material selection as above.
//   CCustomSceneManager::drawAll 0x2d87a9: the solid list, then the transparent list, sorted only
//     when sWindowWidth > 800 (vulkan.cpp flushTransparent, BATCH_GRID.md "drawAll list sorts").
//
// Not applied here (the caller owns them, explicitly): CRootSceneNode::OnRegisterSceneNode
// 0x29c495's camera box test and CSceneManager::isCulled per mesh node. The list is the
// registration as if both passed; vulkan.cpp's existing city path also draws actors unculled.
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
// Unported branches throw: a skin whose skinning is disabled with no process buffers (the
// node-absolute / type-2 transform branch at 0x2b27ca), an ordinary mesh node over a morph
// resource, a material type whose registered renderer has no city Vulkan path, and a skin node
// with no RetailActorDeformationPipeline.

#include "city_view.h"
#include "retail_material_renderer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class RetailActorScene;
class RetailActorSceneNode;
class RetailActorDeformationPipeline;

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
