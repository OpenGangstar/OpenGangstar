#include "retail_scene_manager.h"

#include "retail_actor_material.h"
#include "retail_material_renderer.h"
#include "retail_virtual_timer.h"
#include "retail_visibility.h"

#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

bool RetailSceneManager::isCulled(RetailSceneRenderNode &node) {
    // CSceneManager::isCulled(const ISceneNode*) 0x219d2d.
    if (!culling) // 0x219d3e ldrb [this, #0x37c]
        return false;
    if (!active) // vt+0xac getActiveCamera
        return false;
    const std::int32_t type = node.automaticCulling(); // 0x219d6a bl getAutomaticCulling
    if (type == 2) { // 0x219e28: camera vt+0x150 getViewFrustum, node vt+0x34, SViewFrustum::intersects (GOT +0xc10)
        const RetailVisibilityFrustum &frustum = active->viewFrustum();
        return !retailBatchFrustumIntersects(frustum, node.transformedBoundingBox()); // eors #1
    }
    if (type == 8) { // 0x219df2: the same with SViewFrustum::intersects3 0x219cc1 (GOT +0x3b24)
        const RetailVisibilityFrustum &frustum = active->viewFrustum();
        return !retailBatchFrustumIntersects3(frustum, node.transformedBoundingBox());
    }
    if (type != 1) // 0x219d78
        return false;
    // 0x219d7a: node vt+0x34 first, then the camera's vt+0x150; the box overlap against the ViewArea box (+0x6c min,
    // +0x78 max).
    const RetailBatchBox box = node.transformedBoundingBox();
    const RetailVisibilityFrustum &frustum = active->viewFrustum();
    const auto &fb = frustum.boundingBox;
    const bool overlaps = box.minimum[0] <= fb.maximum[0] && box.minimum[1] <= fb.maximum[1] &&
                          box.minimum[2] <= fb.maximum[2] && box.maximum[0] >= fb.minimum[0] &&
                          box.maximum[1] >= fb.minimum[1] && box.maximum[2] >= fb.minimum[2];
    return !overlaps;
}

RetailBatchBox RetailSceneRenderNode::transformedBoundingBox() {
    throw std::logic_error("ISceneNode vt+0x34 getTransformedBoundingBox (CSceneManager::isCulled 0x219d2d): this node "
                           "has no native bounding box.");
}

RetailBatchBox RetailSceneRenderNode::boundingBox() {
    throw std::logic_error("ISceneNode vt+0x30 getBoundingBox (SDistanceNodeEntry 0x2173d1): this node has no native "
                           "bounding box.");
}

double retailDistanceNodeEntryDistance(const RetailBatchVector &translation, const RetailBatchVector &cameraPosition,
                                       const RetailBatchBox &box) {
    // SDistanceNodeEntry::SDistanceNodeEntry 0x2173d1: 0x2173f6..0x21743c, then 0x217450..0x2174b2.
    const float dx = translation[0] - cameraPosition[0];
    const float dy = translation[1] - cameraPosition[1];
    const float dz = translation[2] - cameraPosition[2];
    const float squared = (dx * dx + dy * dy) + dz * dz;
    const double distance = static_cast<double>(squared); // __aeabi_f2d, stored at +8
    const float ex = box.maximum[0] - box.minimum[0];
    const float ey = box.maximum[1] - box.minimum[1];
    const float ez = box.maximum[2] - box.minimum[2];
    const float extent = (ex * ex + ey * ey) + ez * ez;
    return distance + static_cast<double>(extent) * -0.5; // __aeabi_dmul (0xbfe00000:00000000), __aeabi_dadd
}

RetailVideoLight retailColladaLightData(const CityLight &row) {
    // collada::CLightSceneNode::CLightSceneNode(const CColladaDatabase&, SLight&) 0x2a00f1: the local video::SLight.
    RetailVideoLight light; // 0x2a01b6 SLight::SLight 0x258ef1 (GOT +0x36c0)
    float intensity;
    std::memcpy(&intensity, &row.intensityBits, sizeof intensity);
    const float scale = intensity / 255.0f; // 0x2a01be __aeabi_fdiv(+0x10, 0x437f0000)
    // __aeabi_i2f of each colour byte, then __aeabi_fmul(byte, scale).
    const auto channel = [&](std::size_t k) { return static_cast<float>(row.colour[k]) * scale; };
    // 0x2a01c4..0x2a01fa: +0xf -> sp+0x48, +0xc -> sp+0x3c, +0xd -> sp+0x40, +0xe -> sp+0x44 (Specular, SLight+0x20).
    light.specular[3] = channel(3);
    light.specular[0] = channel(0);
    light.specular[1] = channel(1);
    light.specular[2] = channel(2);
    const auto parameter = [&](std::size_t k) {
        if (!row.parameterBits)
            throw std::logic_error("collada::CLightSceneNode::CLightSceneNode 0x2a00f1 (0x2a02a6 / 0x2a0302 ldr [+0x14]) "
                                   "on SLight '" + row.uid + "' (kind " + std::to_string(row.kind) +
                                   "): its parameter pointer (+0x14) is NULL; the original dereferences it.");
        if (k >= row.parameterBits->size())
            throw std::logic_error("collada::CLightSceneNode::CLightSceneNode 0x2a00f1 on SLight '" + row.uid +
                                   "': parameter word " + std::to_string(k) + " was not decoded for kind " +
                                   std::to_string(row.kind) + ".");
        float value;
        std::memcpy(&value, &(*row.parameterBits)[k], sizeof value);
        return value;
    };
    const auto diffuse = [&] { // sp+0x38 (+0xf), sp+0x2c (+0xc), sp+0x30 (+0xd), sp+0x34 (+0xe): SLight+0x10
        light.diffuse[3] = channel(3);
        light.diffuse[0] = channel(0);
        light.diffuse[1] = channel(1);
        light.diffuse[2] = channel(2);
    };
    switch (row.kind) { // 0x2a01fc ldr [r4, #0x8]: signed compares
    case 1: // 0x2a02c6
        light.type = 0; // sp+0xc4 (SLight+0xa8) = 0
        diffuse();
        light.attenuation = {parameter(0), parameter(1), parameter(2)}; // 0x2a0302..0x2a0312: sp+0x4c..+0x54
        break;
    case 2: // 0x2a026a
        light.type = 1;
        diffuse();
        light.attenuation = {parameter(0), parameter(1), parameter(2)}; // 0x2a02a6..0x2a02b6
        light.outerCone = parameter(3);                                 // 0x2a02b8: sp+0x5c (SLight+0x40)
        light.falloff = parameter(4);                                   // 0x2a02be: sp+0x64 (SLight+0x48)
        break;
    case 3: // 0x2a0210
        light.type = 2;
        diffuse();
        break;
    case 0: // 0x2a031a
        light.type = 3;
        // sp+0x28 (+0xf), sp+0x1c (+0xc), sp+0x20 (+0xd), sp+0x24 (+0xe): Ambient (SLight+0x00).
        light.ambient[3] = channel(3);
        light.ambient[0] = channel(0);
        light.ambient[1] = channel(1);
        light.ambient[2] = channel(2);
        light.diffuse = {0.f, 0.f, 0.f, 0.f};  // 0x2a0354..0x2a035e (0x2a0378: 0.0)
        light.specular = {0.f, 0.f, 0.f, 0.f}; // 0x2a0360..0x2a0366
        break;
    default: // 0x2a020e / 0x2a0318 bne 0x2a024c: the SLight ctor's Type and Diffuse
        break;
    }
    return light;
}

RetailLightSceneNodeState retailColladaLightSceneNode(const CityLight &row) {
    // CColladaFactory::createLight 0x29d375 -> collada::CLightSceneNode ctor 0x2a00f1.
    RetailLightSceneNodeState node; // the ISceneNode ctor 0x274215: +0x120 EAC_BOX
    // Its parentless updateAbsolutePosition 0x274376: +0x24 = getRelativeTransformation() of position (0, 0, 0), the
    // identity rotation and unit scale (ILightSceneNode ctor 0x258ea0's arguments).
    CityNode trs{};
    trs.translation = {0.f, 0.f, 0.f};
    trs.rotation = {0.f, 0.f, 0.f, 1.f};
    trs.scale = {1.f, 1.f, 1.f};
    const RetailSceneMatrix absolute = retailSceneRelative(trs);
    // irr::scene::CLightSceneNode(int, const vector3df&, SColorf, float) 0x25936c with (-1, (0, 0, 0), (1, 1, 1, 1),
    // 1.0f) (0x2a0132..0x2a0160).
    node.lightData = RetailVideoLight{}; // 0x2593c0 SLight::SLight
    node.box.minimum = {-1.f, -1.f, -1.f}; // 0x2593c4..0x2593d4 (0xbf800000)
    node.box.maximum = {1.f, 1.f, 1.f};    // 0x2593d6..0x2593e8 (0x3f800000)
    const std::array<float, 4> colour{1.f, 1.f, 1.f, 1.f};
    node.lightData.radius = 1.f; // 0x2593f2 +0x184
    node.lightData.diffuse = colour; // 0x2593fa..0x259412: +0x158..+0x164
    // 0x259414..0x259470: Specular (+0x168..+0x174) = colour * 0.7f + 0.3f per channel (fmul, then fadd).
    for (std::size_t k = 0; k < 4; ++k)
        node.lightData.specular[k] = colour[k] * 0.7f + 0.3f;
    retailDoLightRecalc(node, absolute, false); // 0x259472 (the recomposed matrix: byte 0, og396 oracle)
    node.lightData = retailColladaLightData(row);       // 0x2a0250 setLightData 0x258e80 (operator= 0x258df5)
    retailDoLightRecalc(node, absolute, false);  // 0x2a0256
    return node;
}

void retailDoLightRecalc(RetailLightSceneNodeState &node, const RetailSceneMatrix &absolute,
                         std::optional<bool> identity) {
    // CLightSceneNode::doLightRecalc 0x259150.
    auto &light = node.lightData;
    light.transform = absolute; // 0x259170 memcpy(+0x194, getAbsoluteTransformation(), 0x41)
    light.transformIdentity = identity;
    const std::int32_t type = light.type; // +0x1f0
    if (static_cast<std::uint32_t>(type) - 1u <= 1u) { // 0x25917e: spot or directional
        light.direction = {0.f, 0.f, 1.f};             // 0x2591ce..0x2591ee
        const auto &m = absolute;                      // 0x2591f4 vt+0x38 again
        const float x = light.direction[0], y = light.direction[1], z = light.direction[2];
        light.direction = {(x * m[0] + y * m[4]) + z * m[8], (x * m[1] + y * m[5]) + z * m[9],
                           (x * m[2] + y * m[6]) + z * m[10]};
        light.direction = retailSceneNormalizeVector(light.direction); // 0x2592a4 GOT +0x2278: 0x20a2d1
    }
    if (static_cast<std::uint32_t>(light.type) <= 1u) { // 0x259186 / 0x2592aa: point or spot
        const float r = (light.radius * light.radius) * 0.5f; // 0x2592b8, 0x2592be (0x3f000000)
        node.box.maximum = {r, r, r};                        // +0x204, +0x208, +0x20c
        std::uint32_t bits;
        std::memcpy(&bits, &r, sizeof bits);
        bits += 0x80000000u; // 0x2592d8 adds r0, r2 (r2 = 0x80000000)
        float negated;
        std::memcpy(&negated, &bits, sizeof negated);
        node.box.minimum = {negated, negated, negated}; // +0x1f8, +0x1fc, +0x200
        node.automaticCulling = 1;                       // 0x2592ee setAutomaticCulling(EAC_BOX)
        light.position = {absolute[12], absolute[13], absolute[14]}; // 0x2592fc vt+0xb8 getAbsolutePosition
    }
    if (light.type == 2) { // 0x25918c cmp #2
        node.box.maximum = {0.f, 0.f, 0.f}; // 0x25919e: +0x204, +0x208, +0x20c, then +0x1f8, +0x1fc, +0x200
        node.box.minimum = {0.f, 0.f, 0.f};
        node.automaticCulling = 0; // 0x2591c8 setAutomaticCulling(EAC_OFF)
    }
}

std::uint32_t retailLightOnRegisterSceneNode(RetailLightSceneNodeState &light, const RetailSceneMatrix &absolute,
                                             std::optional<bool> identity, bool visible,
                                             RetailSceneManager &manager, RetailSceneRenderNode &node) {
    // CLightSceneNode::OnRegisterSceneNode 0x259335.
    retailDoLightRecalc(light, absolute, identity); // 0x25933a
    if (!visible)                                    // 0x259342 ldr [r5, #0x12c]
        return 0;                                    // ISceneNode::OnRegisterSceneNode 0x272871: `bx lr`
    return manager.registerNodeForRendering(node, nullptr, nullptr, 1); // 0x25935e vt+0xbc(this, 0, 0, 1)
}

RetailBatchMaterial RetailSceneDrawAllHost::actorMaterialWords(const RetailActorMaterial &) {
    throw std::logic_error("SMaterial::operator< 0x29ef81 (CCustomSceneManager::drawAll 0x2d87a9 sorts) on a CMaterial's "
                           "SMaterial (CMaterial::get 0x2a2625, an actor node's material): this drawAll host has no "
                           "texture identity owner for its word image.");
}

const RetailVisibilityFrustum &RetailSceneActiveCamera::viewFrustum() {
    throw std::logic_error("ICameraSceneNode vt+0x150 getViewFrustum (CSceneManager::isCulled 0x219d2d): this camera has "
                           "no native ViewArea.");
}

std::uint32_t RetailSceneManager::registerNodeForRendering(RetailSceneRenderNode &node, RetailBatchMaterial *material,
                                                           void *data, std::int32_t renderPass) {
    return registerEntry(node, material, nullptr, data, renderPass);
}

std::uint32_t RetailSceneManager::registerNodeForRendering(RetailSceneRenderNode &node,
                                                           const RetailActorMaterial &material, void *data,
                                                           std::int32_t renderPass) {
    return registerEntry(node, nullptr, &material, data, renderPass);
}

std::uint32_t RetailSceneManager::registerEntry(RetailSceneRenderNode &node, RetailBatchMaterial *material,
                                                const RetailActorMaterial *actorMaterial, void *data,
                                                std::int32_t renderPass) {
    // CCustomSceneManager::registerNodeForRendering 0x2d7b99: isCompiling (+0x3ea) is the load-step-4
    // compile's (RetailBatchGrid); outside it the call is the base CSceneManager::registerNodeForRendering
    // 0x2196fd.
    const auto reject = [this] { // 0x219734
        ++stats[0];
        ++stats[1];
        return 0u;
    };
    const auto accept = [this] { // 0x2197ae
        ++stats[0];
        return 1u;
    };
    const auto transparent = [&] { // 0x21980e: STransparentNodeEntry 0x217331, push_back +0x1c4
        RetailSceneTransparentEntry entry;
        entry.node = &node;
        entry.data = data;
        entry.material = material;
        entry.actorMaterial = actorMaterial;
        const auto translation = node.absoluteTranslation();
        entry.distance = retailTransparentDistance(translation, cameraPosition, node.cameraOffset());
        entry.layer = node.renderingLayer();
        transparents.push_back(entry);
        transparentIsSorted = false;
    };
    const auto solid = [&] { // SDefaultNodeEntry push_back +0x1b0
        solids.push_back({&node, data, material, actorMaterial});
        solidIsSorted = false;
    };
    switch (renderPass) { // 0x219714 cmp r2, #6; bhi: any other pass is rejected
    case 0: // 0x219750 ESNRP_CAMERA
        for (const auto &entry : cameras)
            if (entry.node == &node)
                return reject();
        cameras.push_back({&node, data});
        return accept();
    case 1: { // 0x21978c ESNRP_LIGHT: no isCulled; SDistanceNodeEntry(node, +0x230, data) 0x2173d1, push_back +0x174
        RetailSceneDistanceEntry entry;
        entry.node = &node;
        entry.data = data;
        const auto translation = node.absoluteTranslation(); // vt+0x38 first
        entry.distance = retailDistanceNodeEntryDistance(translation, cameraPosition, node.boundingBox()); // vt+0x30
        lights.push_back(entry);
        return accept(); // 0x2197ae
    }
    case 2: // 0x2197bc ESNRP_SKY_BOX: no isCulled
        skyBoxes.push_back({&node, data});
        return accept();
    case 3: { // 0x2197d0 ESNRP_AUTOMATIC
        if (isCulled(node))
            return reject();
        if (!material && !actorMaterial) { // 0x21987e
            solid();
            return accept();
        }
        if (!renderers)
            throw std::logic_error("CSceneManager::registerNodeForRendering 0x2196fd pass 3 (0x2197e4): the video "
                                   "driver's getMaterialRenderer (vt+0x154) has no registry bound to this scene "
                                   "manager.");
        // The SMaterial +4 type word (OG-390: an actor material's is RetailActorMaterial::type).
        const auto *renderer = renderers->getMaterialRenderer(material ? material->type : actorMaterial->type());
        if (renderer && renderer->record().transparent) // renderer vt+0xc isTransparent
            transparent();
        else
            solid();
        return accept();
    }
    case 4: // 0x219832 ESNRP_SOLID
        if (isCulled(node))
            return reject();
        solid();
        return accept();
    case 5: // 0x21985a ESNRP_SHADOW
        if (isCulled(node))
            return reject();
        shadows.push_back({&node, data});
        return accept();
    case 6: // 0x219724 ESNRP_TRANSPARENT: isCulled, then a transparent entry whatever the material
        if (isCulled(node))
            return reject();
        transparent();
        return accept();
    default:
        return reject();
    }
}

template <class Entry> void RetailSceneManager::renderList(std::vector<Entry> &list) {
    // Each loop rereads the array's data and used count (0x2d88ac..0x2d88ca and the others): an entry
    // pushed by a render call is rendered in the same pass.
    for (std::size_t i = 0; i < list.size(); ++i) {
        const auto entry = list[i];
        entry.node->render(entry.data); // vt+0x1c
    }
}

void RetailSceneManager::drawAll(RetailSceneDrawAllHost &host) {
    if (!host.hasVideoDriver()) // 0x2d87c6
        return;
    host.setDepthRange(0.f, 0.8f); // 0x2d87da vt+0x1c8 (0, 0x3f4ccccd)
    drawn = 0;                     // 0x2d87f0 setAttribute("drawn", 0)
    // 0x2d87fc getAttributeAsBool("Allow_ZWrite_On_Transparent"): the string's only reference is this
    // function (literal 0x2d8b20), so no code sets the attribute and CAttributes answers false.
    host.setOption(0x40, false); // 0x2d8810 vt+0x1d4
    cameraPosition = {0, 0, 0};  // 0x2d881c..0x2d8820
    if (active) {                // +0x22c
        active->onRegisterSceneNode(*this);       // 0x2d8832 vt+0x10
        cameraPosition = active->absolutePosition(); // 0x2d883e vt+0xb8
    }
    lights.clear(); // OG-743, a recorded deviation (SCENE_MANAGER.md): the original's list grows with every frame
    host.registerSceneNodes(*this); // 0x2d8858 vt+0x188

    pass = RetailSceneRenderPass::camera; // 0x2d889e
    renderList(cameras);
    cameras.clear();

    pass = RetailSceneRenderPass::solid; // 0x2d88da
    retailDrawAllSortGate(host.windowWidth(), solidIsSorted, solids.size(), [this, &host] {
        // irr::core::heapsort<SDefaultNodeEntry> 0x29f32d with SDefaultNodeEntry::operator< 0x29f205:
        // unequal materials by SMaterial::operator<, else getRenderVertexCount (vt+0x20) of a then b.
        // OG-515: an actor entry's SMaterial is its CMaterial's word image (the host's actorMaterialWords), made once
        // per sort; the batch buffers' images are the entries' own (updateHashValue mutates them, as the original).
        struct Keyed {
            RetailSceneDefaultEntry entry;
            RetailBatchMaterial *material = nullptr;
            std::size_t index = 0;
        };
        std::vector<RetailBatchMaterial> images;
        images.reserve(solids.size());
        std::vector<Keyed> keyed;
        keyed.reserve(solids.size());
        for (const auto &entry : solids) {
            RetailBatchMaterial *material = entry.material;
            if (!material && entry.actorMaterial)
                material = &images.emplace_back(host.actorMaterialWords(*entry.actorMaterial));
            keyed.push_back({entry, material, keyed.size()});
        }
        RetailSceneSortRecord record;
        if (sortObserver)
            for (const auto &k : keyed) {
                RetailSceneSortRecord::Entry e;
                e.node = k.entry.node;
                e.data = k.entry.data;
                e.actor = k.entry.actorMaterial != nullptr;
                if (k.material)
                    e.before = *k.material;
                try {
                    e.vertices = k.entry.node->renderVertexCount(k.entry.data);
                } catch (const std::exception &) {
                    e.vertices.reset(); // a node with no native vertex count: the oracle's stub refuses it too
                }
                record.entries.push_back(std::move(e));
            }
        retailIrrHeapsort(keyed, [](const Keyed &a, const Keyed &b) {
            if (!a.material || !b.material) // 0x29f214 / 0x29f218
                return false;
            if (retailBatchMaterialNotEqual(*b.material, *a.material)) // 0x29f222: operator!=(b, a)
                return retailBatchMaterialLess(*a.material, *b.material); // 0x29f230
            const std::int32_t left = a.entry.node->renderVertexCount(a.entry.data); // 0x29f242
            return left < b.entry.node->renderVertexCount(b.entry.data);             // 0x29f24e, bge
        });
        for (std::size_t k = 0; k < keyed.size(); ++k)
            solids[k] = keyed[k].entry;
        if (sortObserver) {
            for (const auto &k : keyed) {
                record.order.push_back(k.index);
                if (k.material)
                    record.entries[k.index].after = *k.material;
            }
            sortObserver(record);
        }
    });
    renderList(solids);
    drawn = static_cast<std::int32_t>(solids.size()); // 0x2d8980 setAttribute("drawn", used)
    solids.clear();

    host.setDepthRange(1.f, 1.f);        // 0x2d8b76 (0x3f800000, 0x3f800000)
    pass = RetailSceneRenderPass::skyBox; // 0x2d8b7e
    renderList(skyBoxes);
    skyBoxes.clear();
    host.setDepthRange(0.f, 0.8f); // 0x2d8bc4

    pass = RetailSceneRenderPass::shadow; // 0x2d8998
    renderList(shadows);
    if (!shadows.empty()) // 0x2d89c6
        host.drawStencilShadow(true, shadow, shadow, shadow, shadow); // vt+0xe0 (+0x23c four times)
    shadows.clear();

    pass = RetailSceneRenderPass::transparent; // 0x2d89f4
    retailDrawAllSortGate(host.windowWidth(), transparentIsSorted, transparents.size(), [this, &host] {
        // irr::core::heapsort<STransparentNodeEntry> 0x29f149 with operator< 0x29f005 (retailHeapsort).
        // OG-515: operator< 0x29f005 compares the SMaterials of entries at an equal distance and layer; an actor entry's
        // is its CMaterial's word image (the host's actorMaterialWords), made once per sort.
        std::vector<RetailBatchMaterial> images;
        images.reserve(transparents.size());
        std::vector<RetailBatchMaterial *> materials;
        materials.reserve(transparents.size());
        RetailSceneSortRecord record;
        record.transparent = true;
        const auto key = [&](const RetailSceneTransparentEntry &entry, std::size_t) {
            RetailBatchMaterial *material = entry.material;
            if (!material && entry.actorMaterial)
                material = &images.emplace_back(host.actorMaterialWords(*entry.actorMaterial));
            materials.push_back(material);
            if (sortObserver) {
                RetailSceneSortRecord::Entry e;
                e.node = entry.node;
                e.data = entry.data;
                e.actor = entry.actorMaterial != nullptr;
                if (material)
                    e.before = *material;
                e.distance = entry.distance;
                e.layer = entry.layer;
                record.entries.push_back(std::move(e));
            }
            return RetailTransparentEntry{0, entry.distance, entry.layer, material};
        };
        const auto order = retailSortTransparentList(transparents, key);
        if (sortObserver) {
            for (const auto k : order) {
                record.order.push_back(k);
                if (materials[k])
                    record.entries[k].after = *materials[k];
            }
            sortObserver(record);
        }
    });
    renderList(transparents);
    transparents.clear();

    // 0x2d8a9c CSceneManager::clearDeletionList 0x21967c: the deletion queue holds the nodes
    // addToDeletionQueue received; no ported code queues one, so it is always empty here.
    pass = RetailSceneRenderPass::none; // 0x2d8aa4
}

void RetailSceneManager::update(float timeMs, bool dontAnimate, RetailSceneUpdateHost &host) {
    // CCustomSceneManager::update 0x2d7179.
    if (timeMs == -123456.0f)                               // 0x2d7186 __aeabi_fcmpeq (literal 0xc7f12000)
        sceneTime = static_cast<float>(host.virtualTime()); // 0x2d71ba os::Timer::getTime, __aeabi_ui2f
    else
        sceneTime = sceneTime + timeMs;                     // 0x2d7196 __aeabi_fadd, str +0x380
    if (dontAnimate)                                        // 0x2d71a2 cmp r7, #0
        return;
    host.animateRoot(retailF2uiz(sceneTime));               // 0x2d71a6 __fixunssfsi, root vt+0x14
}
