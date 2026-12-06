#pragma once

#include "city_assets.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class RetailActorScene;
class RetailActorSceneNode;
class RetailMaterialRendererRegistry;
struct RetailActorSceneSource;

// OG-234: the CColladaMeshSceneNode material pass cache (mesh and skin nodes; every class whose
// vt+0x9c is notifyMaterialChanged 0x2a26c1: CColladaMeshSceneNode, collada::CSkinnedMeshSceneNode,
// CModularSkinnedMeshSceneNode, CustomSkinnedMeshSceneNode). Every other node keeps it unread.
//   +0x155 changed: the ctor 0x2a2c38 and prepareMaterial 0x2a2d0e (through vt+0x9c) store 1;
//          notifyMaterialChanged 0x2a26c1 stores 1; OnRegisterSceneNode 0x2a2b72 clears it after
//          onMaterialChanged (vt+0xf4).
//   +0x174 transparent: the core::array<char> (data +0x174, used +0x17c) onMaterialChanged 0x2a2dd9
//          sizes to the mesh's getMeshBufferCount() and fills per node material i from the driver's
//          getMaterialRenderer(type)->isTransparent() (a NULL renderer: 0). Registration reads it:
//          pass 6 when set, 4 otherwise (0x2a2b38).
//   +0x158 / +0x15c: the transparent / solid entries onMaterialChanged counted (reset to 0 first).
struct RetailActorMaterialPasses {
    bool changed = true;
    std::vector<std::uint8_t> transparent;
    std::uint32_t transparentCount = 0, solidCount = 0;
};

// One original root-library CMaterial identity. Nodes retain this owner rather
// than a scalar snapshot; it retains immutable source, never the live actor.
// Static prepared image descriptors only: dynamic CImage replacement is separate.
class RetailActorMaterial {
  public:
    RetailActorMaterial(const RetailActorMaterial &) = delete;
    RetailActorMaterial &operator=(const RetailActorMaterial &) = delete;
    const std::string &uid() const { return identity; }
    uint32_t sourceIndex() const { return index; }
    // OG-246: the SEffect UID IRootSceneNode::getLibraryEffect 0x2b34a5 compares (empty: a NULL UID).
    const std::string &effectUid() const;
    const CityMaterial &current() const { return prepared; }
    RetailMaterialState &state() { return prepared.state; }
    const RetailMaterialState &state() const { return prepared.state; }
    // SMaterial +4 (CMaterial +0x24), the material type: the decoded type until setType. It is the
    // one word the renderer reads (current().mode); there is no second copy.
    std::uint32_t type() const { return static_cast<std::uint32_t>(prepared.mode); }
    // ISceneNode::setMaterialType 0x2729b9's per-material body: a different type is stored at +4 and
    // bit 0 of the dirty word (+0x58) is set (0x2729da..0x2729e8). getMaterial(i) is CMaterial::get
    // 0x2a2625, whose +0x18 effect-image sync (layer-0 texture re-referenced from the effect, dirty
    // bit 1) does run on a textured material's first get (BATCH_GRID.md "CMaterial::get"); it touches
    // neither +4 nor bit 0, and the prepared layer-0 texture already is the effect's image. That dirty
    // bit 1 and dynamic CImage replacement are not modelled for actor materials (ACTOR_MATERIAL.md).
    void setType(std::uint32_t type);
    // OG-273: SMaterial::setTexture(i, texture) 0x21d7e5 on this material's SMaterial (CMaterial +0x20):
    // i > 3 changes nothing (0x21d7f0 `cmp r1, #3; bhi`); the layer word TextureLayer[i].Texture
    // (SMaterial +8 + 8 * i, 0x21d7f4..0x21d7f8) equal to `texture` changes nothing; otherwise the dirty
    // word +0x58 |= 2 (0x21d7fe..0x21d804), the new texture is grabbed, the old one dropped and the word
    // stored (0x21d82c). `texture` is a video driver ITexture identity (RetailVehicleHost::texture, the
    // CTextureManager entry; NULL allowed); the driver keeps ownership, as RetailBillboardMaterial.
    // Initial layer words: a layer the decoded material leaves unbound (layer 0 without
    // current().texture, layer i > 0 without a non-empty additionalTextures[i - 1]) is NULL, so a NULL
    // store there changes nothing. Checked native domain: a bound layer this setter has not written
    // yet is the decoded image, whose driver ITexture identity is not modelled for actor materials
    // (actor images are not CTextureManager entries here), so the first store to a bound layer always
    // differs (the original compares it with the effect image's ITexture). CMaterial::get 0x2a2625's
    // layer-0 image sync, which the original runs in every getMaterial(0) before setTexture (effect
    // +0x18 image != layer word: dirty bit 1, word re-bound to the effect image), is unported here as
    // well (see the class note above: dirty bit 1 and dynamic image replacement are not modelled).
    void setTexture(std::uint32_t layer, const void *texture);
    // The layer word: NULL for an unbound decoded layer, the setTexture store once written, empty while
    // the layer is a bound decoded image. layer < 4.
    std::optional<const void *> texture(std::uint32_t layer) const;

  private:
    friend class RetailActorScene;
    RetailActorMaterial(std::shared_ptr<const RetailActorSceneSource>, uint32_t);
    std::shared_ptr<const RetailActorSceneSource> source;
    uint32_t index;
    std::string identity;
    CityMaterial prepared;
    bool decodedBound(std::uint32_t layer) const;
    std::array<std::optional<const void *>, 4> layers{}; // SMaterial +8 + 8 * i (setTexture stores)
};

// Original traversal contracts differ: recognized color/alpha nodes stop at
// material0; flags visit every own material and then every actual child.
void setRetailActorColor(RetailActorSceneNode &, uint32_t color, uint32_t selector);
void setRetailActorAlpha(RetailActorSceneNode &, uint32_t alpha, uint32_t selector);
void setRetailActorMaterialFlag(RetailActorSceneNode &, uint32_t flag, bool value);

// OG-234 material type (MATERIAL_RENDERERS.md "Material type setter").
// ISceneNode::setMaterialType 0x2729b9: setType on every getMaterial(i), i < getMaterialCount()
// (vt+0x94 / vt+0x98; the node's own materials only, no children, no notification).
void setRetailActorNodeMaterialType(RetailActorSceneNode &, std::uint32_t type);
// The node's vt+0x9c: CColladaMeshSceneNode::notifyMaterialChanged 0x2a26c1 (byte +0x155 = 1) for
// mesh and skin nodes; ISceneNode::notifyMaterialChanged 0x217305 (`bx lr`) for every other class.
void notifyRetailActorMaterialChanged(RetailActorSceneNode &);
// GS3DStuff::SetMaterialType 0x2dc0a5: when getMaterialCount() != 0, setMaterialType 0x2729b9 and
// notifyMaterialChanged (vt+0x9c); then every child (getChildren order), whatever the count.
void setRetailActorMaterialType(RetailActorSceneNode &, std::uint32_t type);
// CustomBillboardSceneNode::setChildrenMaterialType 0x2f7c71: setMaterialType 0x2729b9 on the node
// (no count test, no notifyMaterialChanged), then every child.
void setRetailActorChildrenMaterialType(RetailActorSceneNode &, std::uint32_t type);
// CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a34..0x2a2b74 (a visible mesh or skin node with a
// mesh): while +0x155 is set, onMaterialChanged 0x2a2dd9 over `registry` (the driver's
// getMaterialRenderer, vt+0x154) and +0x155 = 0. Returns the cache registration reads.
const RetailActorMaterialPasses &refreshRetailActorMaterialPasses(RetailActorSceneNode &,
                                                                  const RetailMaterialRendererRegistry &);
// OG-399: CColladaMeshSceneNode::onMaterialChanged 0x2a2dd9 (vt+0xf4) over any CColladaMeshSceneNode's pass cache (an
// actor mesh / skin node's, refreshRetailActorMaterialPasses; a city mesh node's, world_host_boundary.cpp): the one
// implementation. +0x158 = +0x15c = 0 (0x2a2df8..0x2a2e04); +0x174 reallocate(getMeshBufferCount()), used = the count
// (0x2a2e12..0x2a2e42; entries the loop does not reach keep their stored bytes); then for i < the CMaterial count
// (+0x168): getMaterialRenderer(CMaterial::get(+0x160[i]) type) (driver vt+0x154) non-NULL and isTransparent() (vt+0xc):
// byte 1 and +0x158++, otherwise byte 0 and +0x15c++. More CMaterials than buffers throws (0x2a2f3a: the original
// writes past +0x174's used size). It does not touch +0x155 (OnRegisterSceneNode clears it, 0x2a2b72).
void retailColladaMeshOnMaterialChanged(RetailActorMaterialPasses &passes, std::size_t meshBufferCount,
                                        std::size_t materialCount,
                                        const std::function<std::uint32_t(std::size_t)> &materialType,
                                        const RetailMaterialRendererRegistry &registry);
// OG-399: the node classes whose vt+0x9c is CColladaMeshSceneNode::notifyMaterialChanged 0x2a26c1 and whose vt+0xf4 is
// onMaterialChanged 0x2a2dd9: an actor 'daem' / 'daes' node, and an 'emty' node over a mesh (CColladaMeshSceneNode::
// getType 0x2a27b1 answers 'emty' for a database-path-filtered mesh node; its class, and so its vtable, is unchanged).
bool retailActorColladaMeshClass(const RetailActorSceneNode &);
