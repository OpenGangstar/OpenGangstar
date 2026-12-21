#include "retail_actor_material.h"
#include "retail_actor_scene.h"
#include "retail_batch_grid.h"
#include "retail_material_renderer.h"

#include <stdexcept>

RetailActorMaterial::RetailActorMaterial(std::shared_ptr<const RetailActorSceneSource> decoded,
                                         uint32_t sourceIndex)
    : source(std::move(decoded)), index(sourceIndex),
      identity(source->model.materialCatalog.at(index).uid),
      prepared(source->model.materialCatalog.at(index).material) {
    if (const auto end = identity.find('\0'); end != std::string::npos)
        identity.resize(end);
}

const std::string &RetailActorMaterial::effectUid() const { return source->model.materialCatalog.at(index).effectUid; }

namespace {
bool recognized(const RetailActorSceneNode &node) {
    return node.type() == retailSceneMeshType || node.type() == retailSceneSkinnedMeshType;
}
} // namespace

bool retailActorColladaMeshClass(const RetailActorSceneNode &node) {
    return recognized(node) || (node.type() == retailSceneEmptyType && node.mesh());
}
void setRetailActorColor(RetailActorSceneNode &node, uint32_t color, uint32_t selector) {
    if (recognized(node)) {
        node.materialOwner(0)->state().setColor(color, selector);
        return;
    }
    for (auto *child : node.children())
        setRetailActorColor(*child, color, selector);
}
void setRetailActorAlpha(RetailActorSceneNode &node, uint32_t alpha, uint32_t selector) {
    if (recognized(node)) {
        // The original selector test precedes the actual material0 access.
        if (selector == 0)
            node.materialOwner(0)->state().setAlpha(alpha, selector);
        return;
    }
    for (auto *child : node.children())
        setRetailActorAlpha(*child, alpha, selector);
}
void setRetailActorMaterialFlag(RetailActorSceneNode &node, uint32_t flag, bool value) {
    for (size_t i = 0; i < node.materialCount(); ++i)
        node.materialOwner(i)->state().setFlag(flag, value);
    for (auto *child : node.children())
        setRetailActorMaterialFlag(*child, flag, value);
}

void RetailActorMaterial::setType(std::uint32_t type) {
    // 0x2729da: ldr [material, #4]; cmp; beq. 0x2729e0..0x2729e8: str type at +4, dirty word +0x58 |= 1.
    if (static_cast<std::uint32_t>(prepared.mode) == type)
        return;
    prepared.mode = static_cast<CityMaterialMode>(type);
    prepared.state.dirtyFlags |= 1u;
}

void RetailActorMaterial::setTexture(std::uint32_t layer, const void *texture) {
    if (layer > 3) // 0x21d7f0: cmp r1, #3; bhi (return)
        return;
    auto &word = layers[layer];
    if (!word && !decodedBound(layer))
        word = nullptr; // an unbound decoded layer: its SMaterialLayer Texture word is NULL
    if (word && *word == texture) // 0x21d7f8: ldr [r0 + 8 * (i + 1)]; cmp; beq (return)
        return;
    prepared.state.dirtyFlags |= 2u; // 0x21d7fe..0x21d804: +0x58 |= 2
    word = texture;                  // 0x21d82c, after grab(new) / drop(old): the driver owns it
}

std::optional<const void *> RetailActorMaterial::texture(std::uint32_t layer) const {
    if (layer > 3)
        throw std::out_of_range("SMaterial has four texture layers.");
    if (!layers[layer] && !decodedBound(layer))
        return nullptr;
    return layers[layer];
}

const std::string &RetailActorMaterial::decodedTextureName(std::uint32_t layer) const {
    static const std::string none;
    if (layer > 3)
        throw std::out_of_range("SMaterial has four texture layers.");
    if (layer == 0)
        return prepared.texture;
    const auto &more = prepared.additionalTextures;
    return layer - 1 < more.size() ? more[layer - 1] : none;
}

RetailBatchMaterial retailActorMaterialWords(const RetailActorMaterial &material,
                                             const std::function<std::uint32_t(const std::string &)> &texture,
                                             const std::function<std::uint32_t(const void *)> &stored) {
    RetailBatchMaterial m;
    const auto &state = material.state();
    m.word0 = state.vertexColorControl; // +0
    m.type = material.type();           // +4
    m.flags = state.flags;              // +0x28
    m.ambient = state.ambient;          // +0x30
    m.emissive = state.emissive;        // +0x34
    m.specular = state.specular;        // +0x38
    m.diffuse = state.diffuse;          // +0x54
    m.dirty = state.dirtyFlags;         // +0x58
    for (std::uint32_t layer = 0; layer < 4; ++layer) { // +8 + 8 * layer
        // OG-599: a setTexture store stays on every layer, layer 0 included. CMaterial::get 0x2a2625 (run by
        // OnRegisterSceneNode before every registration) re-binds layer 0 only from an effect library image: with
        // +0x18 NULL it returns at 0x2a2630 (beq 0x2a266a) and touches no word. prepareMaterial 0x2a0905 stores a
        // non-NULL +0x18 only from getLibraryImage behind SImage+0xc == 1 (0x2a0db0..0x2a0dc2; NULL at 0x2a0942), and
        // no SImage record of the supplied data has +0xc == 1 (OG-585: 730 images, 0 nonzero). So Vehicle::repair /
        // Update's getMaterial(0).setTexture(0, +408 / +412) is the word the sort reads: a damaged car body sorts with
        // car_texture_damage.
        const auto word = material.texture(layer);
        if (word) {
            m.texture[layer] = *word ? stored(*word) : 0u;
            continue;
        }
        const auto &name = material.decodedTextureName(layer);
        m.texture[layer] = name.empty() ? 0u : texture(name);
        // prepareMaterial's setTexture(0, SImage+0x10) (0x2a0984 / 0x2a0d26) over the ctor's NULL word: +0x58 |= 2
        // (SMaterial::setTexture 0x21d7fe) when the image is not NULL (a NULL image equals the NULL word: 0x21d7fc beq).
        if (layer == 0 && m.texture[0])
            m.dirty |= 2u;
    }
    const auto &current = material.current();
    for (std::size_t t = 0; t < current.textureTransforms.size(); ++t) { // +0x0c + 8 * t
        const auto &tt = current.textureTransforms[t];
        if (tt == cityIdentityTextureTransform)
            continue;
        RetailBatchMatrix tm;
        tm.m[0] = tt[0]; tm.m[4] = tt[1]; tm.m[8] = tt[2];
        tm.m[1] = tt[3]; tm.m[5] = tt[4]; tm.m[9] = tt[5];
        tm.identity = false;
        m.textureMatrix[t] = tm;
    }
    return m;
}

bool RetailActorMaterial::decodedBound(std::uint32_t layer) const {
    // Layer 0 is the effect / base image (current().texture), layers 1..3 additionalTextures[0..2];
    // an empty name is a layer the loader left unbound (Texture word NULL).
    if (layer == 0)
        return !prepared.texture.empty();
    const auto &more = prepared.additionalTextures;
    return layer - 1 < more.size() && !more[layer - 1].empty();
}

void setRetailActorNodeMaterialType(RetailActorSceneNode &node, std::uint32_t type) {
    // 0x2729c8 / 0x2729f4: getMaterialCount (vt+0x98) before every iteration; getMaterial(i) (vt+0x94).
    for (std::size_t i = 0; i < node.materialCount(); ++i)
        node.materialOwner(i)->setType(type);
}

void notifyRetailActorMaterialChanged(RetailActorSceneNode &node) {
    // Only the mesh classes override vt+0x9c (0x2a26c4: strb 1 at +0x155); the rest inherit the empty
    // ISceneNode::notifyMaterialChanged 0x217305 (collada::CParticleSystemSceneNode included). OG-399: the vtable is the
    // class's, so a database-path-filtered mesh node (getType 'emty') keeps 0x2a26c1.
    if (retailActorColladaMeshClass(node))
        node.materialPasses().changed = true;
}

void setRetailActorMaterialType(RetailActorSceneNode &node, std::uint32_t type) {
    // 0x2dc0b0: getMaterialCount() (vt+0x98); non-zero: 0x2dc0da setMaterialType, 0x2dc0e6 vt+0x9c.
    if (node.materialCount()) {
        setRetailActorNodeMaterialType(node, type);
        notifyRetailActorMaterialChanged(node);
    }
    // 0x2dc0b8..0x2dc0d2: getChildren() (+0xf0) list order, recursing.
    for (auto *child : node.children())
        setRetailActorMaterialType(*child, type);
}

void setRetailActorChildrenMaterialType(RetailActorSceneNode &node, std::uint32_t type) {
    // 0x2f7c7e: setMaterialType 0x2729b9 (its own count loop), then 0x2f7c84..0x2f7ca0 every child.
    setRetailActorNodeMaterialType(node, type);
    for (auto *child : node.children())
        setRetailActorChildrenMaterialType(*child, type);
}

void retailColladaMeshOnMaterialChanged(RetailActorMaterialPasses &passes, std::size_t meshBufferCount,
                                        std::size_t materialCount,
                                        const std::function<std::uint32_t(std::size_t)> &materialType,
                                        const RetailMaterialRendererRegistry &registry) {
    // 0x2a2df8..0x2a2e04: +0x158 = +0x15c = 0. 0x2a2e12..0x2a2e42: +0x174 reallocate(getMeshBufferCount()),
    // used (+0x17c) = the count. Entries the loop below does not reach keep their stored bytes.
    passes.transparentCount = passes.solidCount = 0;
    passes.transparent.resize(meshBufferCount);
    // ReadOnlyMaterials (+0x154) is 0 (ctor 0x2a2c30; no port caller sets it), so 0x2a2ed6: for i < the
    // node's CMaterial count (+0x168): getMaterialRenderer(CMaterial::get(+0x160[i]) type) (driver
    // vt+0x154); non-NULL and isTransparent() (vt+0xc): byte 1 and +0x158++; otherwise byte 0 and +0x15c++.
    if (materialCount > passes.transparent.size())
        throw std::logic_error("CColladaMeshSceneNode::onMaterialChanged 0x2a2f3a: more node materials than mesh "
                               "buffers (the original writes past +0x174's used size).");
    for (std::size_t i = 0; i < materialCount; ++i) {
        const auto *renderer = registry.getMaterialRenderer(materialType(i));
        if (renderer && renderer->record().transparent) {
            passes.transparent[i] = 1;
            ++passes.transparentCount;
        } else {
            passes.transparent[i] = 0;
            ++passes.solidCount;
        }
    }
}

const RetailActorMaterialPasses &refreshRetailActorMaterialPasses(RetailActorSceneNode &node,
                                                                  const RetailMaterialRendererRegistry &registry) {
    // OG-399: every CColladaMeshSceneNode class (vt+0xf4), a database-path-filtered ('emty') mesh node included.
    if (!retailActorColladaMeshClass(node))
        throw std::logic_error("CColladaMeshSceneNode::onMaterialChanged on a node that is not a mesh or skin node.");
    auto &passes = node.materialPasses();
    // 0x2a2a32: ldrb +0x155; set: 0x2a2b68 vt+0xf4 onMaterialChanged, 0x2a2b72 strb 0 at +0x155.
    if (!passes.changed)
        return passes;
    const auto *mesh = node.mesh();
    if (!mesh)
        throw std::logic_error("CColladaMeshSceneNode::onMaterialChanged 0x2a2e12: getMeshBufferCount through a "
                               "NULL mesh (+0x14c).");
    retailColladaMeshOnMaterialChanged(passes, mesh->geometry().buffers.size(), node.materialCount(),
                                       [&node](std::size_t i) { return node.materialOwner(i)->type(); }, registry);
    passes.changed = false;
    return passes;
}
