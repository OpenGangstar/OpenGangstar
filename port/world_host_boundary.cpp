#include "world_host_boundary.h"

#include "FileSystemBase.h"
#include "IFileStream.h"
#include "bres_texture.h"
#include "retail_actor_deformation.h"
#include "retail_actor_resource.h"
#include "retail_actor_scene_draw.h"
#include "retail_player_object.h"
#include "retail_visibility.h"
#include "retail_billboard.h"
#include "world_host_visibility.h"
#include "retail_deviation_log.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
float wordFloat(std::uint32_t word) {
    float value;
    std::memcpy(&value, &word, sizeof value);
    return value;
}
} // namespace

// ---------------------------------------------------------------- textures
std::uint64_t RetailVideoDriverTextures::getTexture(const char *path) {
    if (!path)
        throw std::invalid_argument("CTextureManager::getTexture(NULL): the original builds its path string from it.");
    const auto name = retailOpenPath(path); // getAbsolutePath: the name the file system opens
    if (const auto found = byName.find(name); found != byName.end())
        return found->second; // findTexture 0x2b852d
    IFileStream *file = files.openResource(name.c_str()); // createAndOpenFile (vt+0)
    if (!file)
        return 0; // "Could not open file of texture" (0x2b8766): NULL, nothing added
    Image image;
    try {
        image = readTexture(*file); // loadTextureFromFile 0x2b7d31
    } catch (const std::exception &error) {
        // 0x2b873c..0x2b8764: the file's drop, then a NULL texture logs "Could not load texture" (ELL_ERROR) and
        // getTexture returns NULL with nothing added.
        files.closeFile(file);
        std::cerr << "Could not load texture " << name << ": " << error.what() << '\n';
        return 0;
    }
    files.closeFile(file); // file->drop()
    // addTexture 0x2b8279 (the manager keeps the reference; the caller's drop leaves it).
    loaded.push_back(std::make_unique<Texture>(Texture{name, std::move(image)}));
    const auto identity = static_cast<std::uint64_t>(loaded.size());
    byName.emplace(name, identity);
    recordCityTextureLoad(name); // OG-535: the process's texture load order (RetailTextureIdentities)
    return identity;
}

void RetailVideoDriverTextures::removeTexture(std::uint64_t identity) {
    if (identity == 0 || identity > loaded.size() || !loaded[static_cast<std::size_t>(identity - 1)])
        return; // NULL, or not found in the manager's array: no effect
    auto &slot = loaded[static_cast<std::size_t>(identity - 1)];
    byName.erase(slot->name);
    slot.reset(); // drop() of the manager's reference, then the array erase
}

const RetailVideoDriverTextures::Texture *RetailVideoDriverTextures::texture(std::uint64_t identity) const {
    if (identity == 0 || identity > loaded.size())
        return nullptr;
    return loaded[static_cast<std::size_t>(identity - 1)].get();
}

// ---------------------------------------------------------------- the session's texture identities (OG-535)
RetailTextureIdentities::RetailTextureIdentities(FileSystemBase &resources, const RetailVideoDriverTextures &textures)
    : files(resources), driver(textures) {}

void RetailTextureIdentities::bindCompileStream(const RetailBatchCityStream &compile) {
    if (stream && stream != &compile)
        throw std::logic_error("The session's texture identities already number a compile stream's table first.");
    stream = &compile;
    // OG-583: the compile's NULL textures (getTexture NULL at their BRES load) took no slot; they stay NULL here.
    nullNames.insert(compile.nullTextures.begin(), compile.nullTextures.end());
}

const RetailBatchCityStream &RetailTextureIdentities::compileStream() const {
    if (!stream)
        throw std::logic_error("A session texture identity before load step 4's compile stream (the identities' first "
                               "block) exists.");
    return *stream;
}

bool RetailTextureIdentities::known(const std::string &name) const {
    const auto &table = compileStream().textures;
    return std::find(table.begin(), table.end(), name) != table.end() ||
           std::find(extension.begin(), extension.end(), name) != extension.end() || nullNames.count(name);
}

bool RetailTextureIdentities::opens(const std::string &name) const {
    // A video driver record of that name is a loaded ITexture (RetailVideoDriverTextures::getTexture by path).
    for (std::uint64_t id = 1; id <= driver.size(); ++id)
        if (const auto *record = driver.texture(id); record && record->name == name)
            return true;
    // A BRES image: getTexture(getFileDir(bres) + "/" + name), then getTexture(name) (updateExternalResources 0x2adce0 /
    // 0x2add2c), from its first owning BRES, as the renderer loads it; an open that does not decode is NULL too.
    // OG-583: the result its first BRES load recorded (the compile stream's table reads the same one).
    if (const auto loaded = cityBresTextureLoaded(name))
        return *loaded;
    const auto owners = cityImageOwners(name);
    return loadCityBresTexture(files, owners.empty() ? std::string_view{} : std::string_view(owners.front()), name, true)
        .stageEnabled();
}

std::uint32_t RetailTextureIdentities::number(const std::string &name) {
    if (!firstSortNumbering && !opens(name)) {
        nullNames.insert(name); // getTexture returned NULL: no ITexture, nothing added
        return 0;
    }
    return retailBatchCityTextureIdentity(compileStream(), extension, name); // addTexture: the next identity
}

void RetailTextureIdentities::readLoads() {
    // Every getTexture since the last read, in load order (the BRES image tables at their loads, driver loads).
    if (firstSortNumbering)
        return;
    auto loads = cityTextureLoads(loadsRead);
    loadsRead += loads.size();
    for (const auto &name : loads)
        if (!known(name))
            number(name);
}

std::uint32_t RetailTextureIdentities::texture(const std::string &name) {
    if (name.empty())
        return 0;
    readLoads();
    if (nullNames.count(name))
        return 0;
    const auto &table = compileStream().textures;
    if (std::find(table.begin(), table.end(), name) != table.end() ||
        std::find(extension.begin(), extension.end(), name) != extension.end())
        return retailBatchCityTextureIdentity(*stream, extension, name);
    return number(name); // a name no load reported (a resource built in memory): getTexture now
}

std::uint32_t RetailTextureIdentities::driverTexture(std::uint64_t identity) {
    if (!identity)
        return 0;
    const auto *record = driver.texture(identity);
    if (!record)
        throw std::logic_error("SMaterial texture word " + std::to_string(identity) +
                               ": not a texture of the video driver's CTextureManager.");
    if (firstSortNumbering) {
        // OG-515's sun glow words: the raw driver identity.
        if (identity > 0xffffffffull)
            throw std::logic_error("SMaterial texture word: a driver texture identity wider than the original's 32-bit "
                                   "ITexture pointer.");
        return static_cast<std::uint32_t>(identity);
    }
    return texture(record->name);
}

std::uint32_t RetailTextureIdentities::storedTexture(const void *word) {
    if (!word)
        return 0;
    for (std::uint64_t id = 1; id <= driver.size(); ++id)
        if (const auto *record = driver.texture(id); record == word)
            return texture(record->name);
    throw std::logic_error("SMaterial::setTexture stored a texture that is not one of the video driver's "
                           "(CTextureManager) records.");
}

void RetailTextureIdentities::numberImageTable(const std::shared_ptr<const RetailActorSceneSource> &source) {
    if (!source)
        throw std::logic_error("CResFileManager::updateExternalResources 0x2adb90 without a decoded resource.");
    if (!numberedSources.emplace(source.get(), source).second)
        return;
    for (const auto &image : source->model.images)
        if (!image.empty())
            texture(image);
}

// ---------------------------------------------------------------- fog
void RetailVideoDriverFog::setFog(std::uint32_t fogColor, bool fogLinear, float fogStart, float fogEnd,
                                  float fogDensity, bool fogPixel, bool fogRange) {
    // CNullDriver::setFog 0x2bf7a5.
    color = fogColor;
    linear = fogLinear;
    start = fogStart;
    end = fogEnd;
    density = fogDensity;
    pixelFog = fogPixel;
    rangeFog = fogRange;
    set = true;
    // CCommonGLDriver::setFog 0x2c5524..
    if (fogLinear) {
        glMode = glLinear; // glFogf(GL_FOG_MODE 0xb65, 9729.0f)
        glStart = fogStart; // glFogf(GL_FOG_START 0xb63, start)
        glEnd = fogEnd;     // glFogf(GL_FOG_END 0xb64, end)
    } else {
        glMode = glExp;         // glFogf(GL_FOG_MODE, 2048.0f)
        glDensity = fogDensity; // glFogf(GL_FOG_DENSITY 0xb62, density)
    }
    glHint = fogPixel ? glNicest : glFastest; // glHint(GL_FOG_HINT 0xc54, ...)
    // __aeabi_i2f(byte i) * 0x3b808081 per byte, then glFogfv(GL_FOG_COLOR 0xb66, color).
    const float scale = wordFloat(0x3b808081u);
    for (std::size_t i = 0; i < 4; ++i)
        glColor[i] = static_cast<float>(static_cast<std::int32_t>((fogColor >> (8 * i)) & 0xffu)) * scale;
}

// ---------------------------------------------------------------- scene-node statements
RetailTrailMeshNode retailTrailCreateMeshSceneNode(const RetailTrail &trail, std::uint64_t trailTexture) {
    RetailTrailMeshNode node;
    node.trail = &trail;
    node.name = "TrailMesh";       // setName (vt+0x28)
    node.material.setType(25);     // ISceneNode::setMaterialType 0x2729b9
    node.material.state.setFlag(256, false); // ISceneNode::setMaterialFlag 0x273d95
    node.material.state.setFlag(128, true);
    node.material.state.setFlag(16, false);
    node.material.state.setFlag(2, false);
    node.automaticCulling = 0;     // setAutomaticCulling 0x272a31(EAC_OFF)
    // setVisible(false) (vt+0x50): the trail's own visibility, false after Trail::Init.
    if (trail.visible())
        throw std::logic_error("Trail::CreateMeshSceneNode runs from Trail::Init, before any Trail::setVisible.");
    node.material.setTexture(0, trailTexture); // ISceneNode::setMaterialTexture 0x272929
    return node;
}

// OG-431: the trace draw both frames submit (moved from vulkan.cpp's SessionFrameRenderer, OG-286c).
RetailVideoDriverVertexDraw retailBulletTraceVertexDraw(const RetailBulletTraceDraw &record) {
    // The ctor's SMaterial: setMaterialType(13) trans_add with flags 2, 256, 512 and 1024 off over the SMaterial
    // ctor's 0x387: depth test on (128), depth mask off (256), culling off (512), the state the type-13 material
    // pipeline has (transparent: no depth write, LEQUAL, no culling, the trans_add glBlendFunc). OG-286c review:
    // the whole word is that ctor's 0x85 (flag 2 off keeps the color-material bit 4), as the throw below says.
    const auto flags = record.material.state.flags;
    if (record.material.type != 13u || flags != 0x85u)
        throw std::logic_error("BulletTraceManager::render 0x2f09c5: a trace SMaterial of type " +
                               std::to_string(record.material.type) + ", flags " + std::to_string(flags) +
                               " (both frames have the type-13 depth-tested, unwritten, unculled pipeline only).");
    if (record.world != retailSceneIdentity)
        throw std::logic_error("BulletTraceManager::render 0x2f09c5: a trace draw whose world transform is not its "
                               "setTransform(ETS_WORLD, identity).");
    if (record.vertexCount > record.vertices.size() || std::size_t(record.primitiveCount) * 3 > record.indices.size())
        throw std::logic_error("BulletTraceManager::render 0x2f09c5: a draw past the manager's 24 vertices / indices.");
    RetailVideoDriverVertexDraw draw;
    draw.source = RetailVideoDriverVertexDraw::Source::bulletTrace;
    draw.world = record.world;
    draw.material = record.material;
    draw.primitiveCount = record.primitiveCount;
    for (std::uint32_t i = 0; i < record.vertexCount; ++i) {
        const auto &source = record.vertices[i];
        draw.vertices.push_back({source.position, source.normal, source.color, {source.u, source.v}});
    }
    draw.indices.assign(record.indices.begin(), record.indices.begin() + std::size_t(record.primitiveCount) * 3);
    return draw;
}

// OG-651: the trail draw both frames can submit.
RetailVideoDriverVertexDraw retailTrailVertexDraw(const RetailTrailMeshNode &node, const RetailSceneMatrix &world) {
    if (!node.trail)
        throw std::logic_error("CMeshSceneNode::render 0x25a551 on a TrailMesh node without its Trail.");
    // Trail::CreateMeshSceneNode 0x348cfd leaves flags 0x285 of the SMaterial ctor's 0x387 (16 is clear already).
    // setBasicRenderStates 0x2c6661 reads them as: depth test on (0x80) with LEQUAL, depth mask off (type 25 is
    // transparent and option 0x40 is clear), GL_CULL_FACE with GL_BACK (0x200 without 0x400), fog (0x10) and lighting
    // (2) off. It issues no glPolygonOffset.
    if (node.material.type != 25u || node.material.state.flags != 0x285u)
        throw std::logic_error("CMeshSceneNode::render 0x25a551: a TrailMesh SMaterial of type " +
                               std::to_string(node.material.type) + ", flags " +
                               std::to_string(node.material.state.flags) +
                               " (Trail::CreateMeshSceneNode's are type 25, flags 0x285).");
    const auto &trail = *node.trail;
    const auto used = trail.indexCount();
    if (used > trail.indices().size() || used % 3 != 0)
        throw std::logic_error("CMeshSceneNode::render 0x25a551: a Trail's used index count " + std::to_string(used) +
                               " is not whole triangles of its index pattern.");
    RetailVideoDriverVertexDraw draw;
    draw.source = RetailVideoDriverVertexDraw::Source::trail;
    draw.world = world;
    draw.material = node.material;
    draw.primitiveCount = used / 3;
    draw.vertices.reserve(trail.vertices().size());
    for (const auto &v : trail.vertices())
        draw.vertices.push_back({v.position, v.normal, v.color, v.uv});
    draw.indices.assign(trail.indices().begin(), trail.indices().begin() + used);
    for (const auto index : draw.indices)
        if (index >= draw.vertices.size())
            throw std::logic_error("CMeshSceneNode::render 0x25a551: a Trail index past its mesh.");
    return draw;
}

// ---------------------------------------------------------------- the bullet trace host
struct RetailWorldSessionBoundary::BulletHost final : RetailBulletTraceSceneHost {
    RetailWorldSessionBoundary &b;
    explicit BulletHost(RetailWorldSessionBoundary &boundary) : b(boundary) {}
    std::int32_t traceRand48() override { return b.o.random.lrand48(); } // PlayBulletTrace's lrand48
    // render 0x2f09c5: getActiveCamera()->getAbsolutePosition() (vt+0xb8: the stored +0x24 translation). OG-377
    // (OG-373 review F2): the CameraManager camera's +0x24 as its last OnAnimate stored it (cameraAbsolute()).
    RetailEffectPoint cameraAbsolutePosition() override {
        return b.cameraAbsolutePosition("BulletTraceManager::render 0x2f09c5");
    }

  protected:
    // OG-431: OnAnimate 0x2f064d's impact calls and render 0x2f09c5's driver calls are RetailBulletTraceSceneHost's
    // (retail_weapon_effects.cpp, shared with CityRender); these are the session's owners they reach.
    RetailActorScene &bulletImpact(std::size_t i) override { return b.impact(i); }
    const RetailBillboardMaterial &bulletTraceMaterial() override {
        if (!b.material)
            throw std::logic_error("BulletTraceManager::render before the ctor's material (createBulletImpacts).");
        return *b.material;
    }
    std::optional<RetailBillboardMaterial> &driverMaterial() override { return b.pendingMaterial; }
    void recordBulletTraceDraw(const RetailBulletTraceDraw &draw) override {
        b.o.driver.callOrder.push_back(
            {RetailVideoDriverCall::Kind::bulletTraceDraw, static_cast<std::uint32_t>(b.draws.size())});
        b.draws.push_back(draw);
    }
};

// ---------------------------------------------------------------- the manager's ISceneNode side
// BulletTraceManager::OnRegisterSceneNode 0x2f035d reaches its own ISceneNode words and the scene
// manager (+0x118) through this node (OG-338); the scene manager's registration and drawAll reach it
// as a registered node (OG-343). BulletTraceManager vtable 0x4a9d48 (address point +0x1c): vt+0x10
// OnRegisterSceneNode 0x2f035d, vt+0x14 OnAnimate 0x2f064d, vt+0x1c render 0x2f09c5, and ISceneNode's
// getAbsoluteTransformation 0x272875 (vt+0x38), getCameraOffset 0x272ac5 (vt+0xe8) and
// getRenderingLayer 0x272ad5 (vt+0xf0).
struct RetailWorldSessionBoundary::BulletSceneNode final : RetailBulletTraceSceneNode, RetailSceneRenderNode {
    RetailWorldSessionBoundary &b;
    explicit BulletSceneNode(RetailWorldSessionBoundary &boundary) : b(boundary) {}
    // ISceneNode ctor 0x274215 (0x27424a movs r0, #1; 0x274338 str at +0x120): EAC_BOX. Neither
    // BulletTraceManager() 0x2f0f89 nor GS3DStuff::load calls setAutomaticCulling on the manager.
    std::int32_t culling = 1;
    std::int32_t automaticCulling() override { return culling; }             // 0x272a39: ldr [this, #0x120]
    void setAutomaticCulling(std::int32_t type) override { culling = type; } // 0x272a31: str [this, #0x120]
    // sceneManager (+0x118) vt+0xbc: the game's CCustomSceneManager::registerNodeForRendering 0x2d7b99
    // (CCustomSceneManager vtable 0x4a71d0, slot +0xbc), which outside the load-step-4 compile is
    // CSceneManager::registerNodeForRendering 0x2196fd: pass 6 is isCulled (EAC_OFF: not culled), then the
    // transparent entry (0x219896, +0x1c4) the scene manager's drawAll renders.
    void registerNodeForRendering(const void *material, const void *data, std::int32_t pass) override {
        if (material)
            throw std::logic_error("BulletTraceManager::OnRegisterSceneNode 0x2f035d passes a NULL material.");
        b.registerNode(RenderNode::bulletManager, 0, *this, nullptr, const_cast<void *>(data), pass);
    }
    // getAbsoluteTransformation (+0x24) row 3: the ISceneNode ctor's updateAbsolutePosition (0x274376, no
    // parent) over BulletTraceManager()'s position (0, 0, 0) (0x2f0fc4, literal 0x2f11a4). OnAnimate 0x2f064d
    // never calls ISceneNode::OnAnimate / updateAbsolutePosition, and nothing moves the manager.
    RetailBatchVector absoluteTranslation() override { return {0.f, 0.f, 0.f}; }
    float cameraOffset() override { return 0.f; }      // +0x140: the ctor's 0.0 (0x27436c, literal 0x274394)
    std::int32_t renderingLayer() override { return 0; } // +0x144: the ctor's 0 (0x274372)
    void render(void *) override { // vt+0x1c BulletTraceManager::render 0x2f09c5 (the data is unused)
        if (!b.bullets)
            throw std::logic_error("BulletTraceManager::render 0x2f09c5 registered before root addChild(manager).");
        b.bullets->render();
    }
    [[noreturn]] std::int32_t renderVertexCount(void *) override {
        throw std::logic_error("SDefaultNodeEntry::operator< 0x29f205 on the BulletTraceManager: it registers only "
                               "pass 6, never the solid list.");
    }
};

// The CameraManager's camera (CameraManager +0x8, addCameraSceneNode(NULL, ...) 0x332539: an
// irr::scene::CCameraSceneNode made the active camera) as the scene manager's active camera. OG-358:
// CSceneManager::addCameraSceneNode 0x218a45 replaces the NULL parent by the root (0x218aa8), so the camera is a
// root child; the root's absolute transformation is the identity, so its absolute translation is its position.
struct RetailWorldSessionBoundary::ActiveCamera final : RetailSceneActiveCamera {
    RetailWorldSessionBoundary &b;
    explicit ActiveCamera(RetailWorldSessionBoundary &boundary) : b(boundary) {}
    void onRegisterSceneNode(RetailSceneManager &manager) override { // vt+0x10 (drawAll 0x2d8832)
        if (&manager != &b.scene)
            throw std::logic_error("CCameraSceneNode::OnRegisterSceneNode 0x256fbd from a manager other than the "
                                   "session's (the camera's SceneManager +0x118).");
        b.cameraOnRegisterSceneNode();
    }
    // vt+0xb8 getAbsolutePosition (drawAll 0x2d883e): the stored +0x24 translation (OG-377, OG-373 review F2).
    RetailBatchVector absolutePosition() override {
        return b.cameraAbsolutePosition("CCustomSceneManager::drawAll 0x2d883e");
    }
    // OG-381: vt+0x150 getViewFrustum 0x256369: the ViewArea (+0x178) the last OnRegisterSceneNode stored. drawAll
    // calls that first (0x2d8832), so every isCulled / batch-grid read in a drawAll sees this draw's.
    const RetailVisibilityFrustum &viewFrustum() override {
        if (!b.cameraFrustum)
            throw std::logic_error("CCameraSceneNode::getViewFrustum 0x256369 before the camera's first "
                                   "OnRegisterSceneNode 0x256fbd: the SViewFrustum ctor 0x25662c's ViewArea (cameraPosition.Y "
                                   "never written).");
        return *b.cameraFrustum;
    }
};

// OG-377: the CameraManager camera as its ESNRP_CAMERA entry. Pass 0 (0x219750) never calls isCulled or the
// transparent entry's getters, and the solid sort never sees it.
struct RetailWorldSessionBoundary::CameraRenderNode final : RetailSceneRenderNode {
    RetailWorldSessionBoundary &b;
    explicit CameraRenderNode(RetailWorldSessionBoundary &boundary) : b(boundary) {}
    [[noreturn]] static void notCalled(const char *what) {
        throw std::logic_error(std::string(what) + " of the CameraManager camera: it registers only ESNRP_CAMERA "
                                                   "(CSceneManager::registerNodeForRendering 0x219750), which reads none.");
    }
    std::int32_t automaticCulling() override { notCalled("isCulled 0x219d2d"); }
    RetailBatchVector absoluteTranslation() override { notCalled("STransparentNodeEntry 0x217331"); }
    float cameraOffset() override { notCalled("getCameraOffset"); }
    std::int32_t renderingLayer() override { notCalled("getRenderingLayer"); }
    std::int32_t renderVertexCount(void *) override { notCalled("SDefaultNodeEntry::operator< 0x29f205"); }
    void render(void *) override {
        // CCameraSceneNode::render 0x256324: SceneManager (+0x118) getVideoDriver (vt+0x1c; the application's driver,
        // never NULL here), setTransform(ETS_PROJECTION, +0x284) (vt+0x3c, 0x256348), setTransform(ETS_VIEW, +0x1fc)
        // (0x256358). The matrices are those the last OnRegisterSceneNode left (its ViewArea's).
        if (!b.cameraFrustum)
            throw std::logic_error("CCameraSceneNode::render 0x256324 before the camera's first OnRegisterSceneNode "
                                   "0x256fbd (its pass-0 entry comes from that call).");
        b.o.driver.transforms.setTransform(RetailVideoDriverTransforms::projection, b.cameraFrustum->projection);
        b.o.driver.transforms.setTransform(RetailVideoDriverTransforms::view, b.cameraFrustum->view);
        RetailVideoDriverCall projection{RetailVideoDriverCall::Kind::projection};
        projection.matrix = b.cameraFrustum->projection;
        b.o.driver.callOrder.push_back(projection);
        RetailVideoDriverCall view{RetailVideoDriverCall::Kind::view};
        view.matrix = b.cameraFrustum->view;
        b.o.driver.callOrder.push_back(view);
    }
};

// OG-381: compileBatch's CBatchGridSceneNode<SBoundedSegment> (vtable 0x4a7da8, address point +0x1c) on the session's
// scene manager: as the manager's registered node (vt+0x1c IBatchSceneNode::render 0x2b7975, vt+0x34
// IBatchSceneNode::getTransformedBoundingBox 0x2b7231, vt+0x38 / vt+0xe8 / vt+0xf0 / vt+0x20 ISceneNode's
// getAbsoluteTransformation 0x272875, getCameraOffset 0x272ac5, getRenderingLayer 0x272ad5 and getRenderVertexCount
// 0x2172fd) and as the host of its OnRegisterSceneNode 0x2da2e1 (its SceneManager +0x118 is the session's).
struct RetailWorldSessionBoundary::BatchGridSceneNode final : RetailSceneRenderNode, RetailBatchGridSceneHost {
    RetailWorldSessionBoundary &b;
    explicit BatchGridSceneNode(RetailWorldSessionBoundary &boundary) : b(boundary) {}
    RetailWorldSessionBoundary::BatchGridNode &node(const char *caller) {
        if (!b.gridNode)
            throw std::logic_error(std::string(caller) + " before load step 4's compileBatch 0x2d94c5 (+0x3d8 NULL).");
        return *b.gridNode;
    }
    // ---- RetailSceneRenderNode
    std::int32_t automaticCulling() override { return node("getAutomaticCulling 0x272a39").automaticCulling; }
    RetailBatchVector absoluteTranslation() override {
        const auto &m = node("getAbsoluteTransformation 0x272875").absolute;
        return {m[12], m[13], m[14]};
    }
    float cameraOffset() override { return 0.f; }        // +0x140: the ISceneNode ctor's 0.0 (nothing sets it)
    std::int32_t renderingLayer() override { return 0; } // +0x144: the ISceneNode ctor's 0
    // ISceneNode::getRenderVertexCount 0x2172fd: -1 (CBatchGridSceneNode does not override it).
    std::int32_t renderVertexCount(void *) override { return -1; }
    // IBatchSceneNode::getTransformedBoundingBox 0x2b7231 -> getBoundingBox 0x2b7241: the mesh's (+0x148 vt+0xc)
    // bounding box, untransformed.
    RetailBatchBox transformedBoundingBox() override { return node("getTransformedBoundingBox 0x2b7231").grid->bounds(); }
    void render(void *data) override {
        // IBatchSceneNode::render 0x2b7975: SceneManager vt+0x1c getVideoDriver (the application's driver, never NULL
        // here); setTransform(ETS_WORLD, +0x24) (vt+0x3c, 0x2b7998); getOption(0x80) (vt+0x1d0, 0x2b79a6); when set,
        // setOption(0x80, false) (vt+0x1d4, 0x2b7a08: the flush); renderBatch 0x2b7825 for data - 1, or for every
        // opaque batch when data is NULL; when it was set, setOption(0x80, true) (0x2b79d2).
        auto &grid = node("IBatchSceneNode::render 0x2b7975");
        b.o.driver.transforms.setTransform(RetailVideoDriverTransforms::world, grid.absolute);
        if (!b.o.driverOption)
            throw std::logic_error("CNullDriver::getOption 0x2bf761 (IBatchSceneNode::render 0x2b79a6): no application "
                                   "option word was lent to the session boundary.");
        const bool batching = b.o.driverOption(0x80);
        if (batching)
            b.driverSetOption(0x80, false, "IBatchSceneNode::render 0x2b7a08");
        const auto value = reinterpret_cast<std::uintptr_t>(data);
        const auto draws =
            grid.grid->renderBatches(value ? std::optional<std::uint32_t>(static_cast<std::uint32_t>(value - 1))
                                           : std::nullopt);
        for (const auto &draw : draws) {
            // renderBatch 0x2b78ac..0x2b78c6: setMaterial(getMeshBuffer(b)->getMaterial()), drawMeshBuffer(buffer).
            RetailVideoDriverBatchDraw record;
            record.batch = draw.batch;
            record.material = grid.grid->bufferMaterial(draw.batch);
            record.indices = draw.indices;
            record.rebuilt = draw.rebuilt;
            b.o.driver.callOrder.push_back(
                {RetailVideoDriverCall::Kind::batchDraw, static_cast<std::uint32_t>(b.o.driver.batchDraws.size())});
            b.o.driver.batchDraws.push_back(std::move(record));
        }
        if (batching)
            b.driverSetOption(0x80, true, "IBatchSceneNode::render 0x2b79d2");
    }
    // ---- RetailBatchGridSceneHost (CBatchGridSceneNode::OnRegisterSceneNode 0x2da2e1)
    bool isVisible() override { return node("ISceneNode::isVisible 0x272881").visible; }
    bool isCullingEnabled() override { return b.scene.isCullingEnabled(); }
    bool isCulled() override { return b.scene.isCulled(*this); }
    void disableCulling() override { b.scene.disableCulling(); }
    void enableCulling() override { b.scene.enableCulling(); }
    const RetailVisibilityFrustum &viewFrustum() override {
        auto *camera = b.scene.activeCamera();
        if (!camera)
            throw std::logic_error("CBatchGridSceneNode::OnRegisterSceneNode 0x2da392: getActiveCamera() is NULL (the "
                                   "original calls getViewFrustum through it).");
        return camera->viewFrustum();
    }
    std::uint32_t tickCount() override {
        if (!b.o.tickCount)
            throw std::logic_error("irr::os::Timer::TickCount 0x4b6154 (CBatchGridSceneNode::OnRegisterSceneNode "
                                   "0x2da2e1): no device virtual timer was lent to the session boundary.");
        return b.o.tickCount();
    }
    void registerNodeForRendering(RetailBatchMaterial *material, std::uint32_t data, std::int32_t pass) override {
        b.registerNode(RenderNode::batchGrid, 0, *this, material,
                       reinterpret_cast<void *>(static_cast<std::uintptr_t>(data)), pass);
    }
};

// OG-387: load step 7's CustomSkyBoxSceneNode (vtable 0x4aa988) as the scene manager's ESNRP_SKY_BOX node. Pass 2
// (0x2197bc) calls neither isCulled nor the transparent entry's getters, and drawAll's sky pass only renders it.
struct RetailWorldSessionBoundary::SkyBoxRenderNode final : RetailSceneRenderNode {
    RetailWorldSessionBoundary &b;
    explicit SkyBoxRenderNode(RetailWorldSessionBoundary &boundary) : b(boundary) {}
    [[noreturn]] static void notCalled(const char *what) {
        throw std::logic_error(std::string(what) + " of the sky box: it registers only ESNRP_SKY_BOX "
                                                   "(CSceneManager::registerNodeForRendering 0x2197bc), which reads none.");
    }
    std::int32_t automaticCulling() override { notCalled("isCulled 0x219d2d"); }
    RetailBatchVector absoluteTranslation() override { notCalled("STransparentNodeEntry 0x217331"); }
    float cameraOffset() override { notCalled("getCameraOffset"); }
    std::int32_t renderingLayer() override { notCalled("getRenderingLayer"); }
    std::int32_t renderVertexCount(void *) override { notCalled("SDefaultNodeEntry::operator< 0x29f205"); }
    // OG-391: CustomSkyBoxSceneNode::render 0x2f9591 (drawAll's ESNRP_SKY_BOX pass, 0x2d8b7e), through the one sky model
    // (RetailSkyBox::render, OG-132; the switch-off CityRender's updateCitySky runs the same function):
    //   SceneManager (+0x118) vt+0x1c getVideoDriver (the application's) and vt+0xac getActiveCamera; either NULL
    //     returns (0x2f95be / 0x2f95c4);
    //   world = getAbsoluteTransformation() with the camera's getAbsolutePosition (vt+0xb8) as translation;
    //     setTransform(ETS_WORLD, world) (vt+0x3c, 0x2f9608);
    //   the hidden sun: setPosition(normalize(anchor getPosition (vt+0xb0)) * 1000) (vt+0xb4), updateAbsolutePosition
    //     (vt+0xd0) under the camera, render(NULL) (vt+0x1c: its vertices only);
    //   setTransform(ETS_WORLD, world) (0x2f9680), setMaterial(+0x890) (vt+0x44, 0x2f968e), drawVertexPrimitiveList(
    //     +0x208 vertices, +0x160 indices, 0, 46, 28, EVT_STANDARD, EPT_TRIANGLES, EIT_16BIT, NULL) (vt+0xa8, 0x2f96ba),
    //     then the driver's flush (vt+0x1d8, 0x2f96c6: CCommonGLDriver::flush 0x2c5fa1, the dynamic batch's owner).
    void render(void *) override {
        if (!b.skyOwner || !b.sky)
            throw std::logic_error("CustomSkyBoxSceneNode::render 0x2f9591 before load step 7's sky box.");
        auto *active = b.scene.activeCamera();
        RetailSkyBox::RenderInput in;
        in.cameraAndDriver = active != nullptr; // getVideoDriver is the application's (never NULL here)
        if (in.cameraAndDriver) {
            if (active != b.camera.get())
                throw std::logic_error("CustomSkyBoxSceneNode::render 0x2f9591 under an active camera other than the "
                                       "CameraManager's (its getTarget / getUpVector have no native owner).");
            if (!b.sky->absolute)
                throw std::logic_error("CustomSkyBoxSceneNode::render 0x2f9591 (getAbsoluteTransformation): the sky "
                                       "box's +0x24 before its first OnAnimate.");
            in.absolute = *b.sky->absolute;
            const auto camera = b.cameraAbsolutePosition("CustomSkyBoxSceneNode::render 0x2f95e4");
            in.cameraPosition = {camera[0], camera[1], camera[2]};
            const auto &node = b.o.camera.node;
            in.cameraTarget = {node.target[0], node.target[1], node.target[2]}; // CCameraSceneNode::getTarget +0x150
            in.cameraUp = {node.up[0], node.up[1], node.up[2]};                 // getUpVector
            in.cameraAbsolute = *b.cameraStored;  // the sun's parent (the camera's +0x24)
            in.anchorPosition = b.sunPosition(); // the step-4 sunNode's getPosition (vt+0xb0)
        }
        const auto result = b.skyOwner->render(in);
        if (!result.ran)
            return;
        auto &driver = b.o.driver;
        driver.transforms.setTransform(RetailVideoDriverTransforms::world, result.world); // 0x2f9608
        driver.transforms.setTransform(RetailVideoDriverTransforms::world, result.world); // 0x2f9680
        RetailVideoDriverVertexDraw draw;
        draw.source = RetailVideoDriverVertexDraw::Source::skyBox;
        draw.world = result.world;
        draw.material = b.skyOwner->material();
        draw.vertices.assign(b.skyOwner->vertices().begin(), b.skyOwner->vertices().end());
        draw.indices.assign(b.skyOwner->indices().begin(), b.skyOwner->indices().end());
        draw.primitiveCount = retailSkyBoxPrimitiveCount;
        driver.callOrder.push_back(
            {RetailVideoDriverCall::Kind::vertexDraw, static_cast<std::uint32_t>(driver.vertexDraws.size())});
        driver.vertexDraws.push_back(std::move(draw));
        driver.dynamicBatch.flush(); // 0x2f96c6 vt+0x1d8
    }
};

// OG-391: load step 8's sun glow (irr::scene::CBillboardSceneNode, vtable 0x486fd0) as the scene manager's node: the
// ISceneNode subobject at +4 that OnRegisterSceneNode 0x2521f1 registers (0x252218 `adds r5, r2, #4`). Its words:
//   +0x120 getAutomaticCulling: the ISceneNode ctor's EAC_BOX (CBillboardSceneNode ctor 0x25250d -> ISceneNode ctor;
//     neither addBillboardSceneNode 0x21895d nor GS3DStuff::load step 8 (0x2e006c..0x2e01a0) calls
//     setAutomaticCulling 0x272a30; og391_scene_nodes.py reads 1 from the real ctor);
//   vt+0x34 getTransformedBoundingBox: ISceneNode 0x272b05 (not overridden): while +0x128 has 0x200 (every
//     updateAbsolutePosition recompute sets it) transformBoxEx(+0x24, getBoundingBox()) into the +0xd4 cache and 0x200
//     cleared; the box (CBillboardSceneNode::getBoundingBox 0x251f41: setSize 0x252291's) never changes after step 8
//     and the glow's +0x24 changes only at a recompute, so the cache is always that transform of the stored +0x24;
//   vt+0x38 words 12..14, vt+0xe8 getCameraOffset (+0x140, the ctor's 0.0), vt+0xf0 getRenderingLayer (+0x144: step 8's
//     setRenderingLayer(-1));
//   vt+0x1c render: CBillboardSceneNode::render 0x252759 (through the thunk 0x252744);
//   getRenderVertexCount: ISceneNode 0x2172fd (-1; not overridden).
struct RetailWorldSessionBoundary::SunGlowRenderNode final : RetailSceneRenderNode {
    RetailWorldSessionBoundary &b;
    explicit SunGlowRenderNode(RetailWorldSessionBoundary &boundary) : b(boundary) {}
    const RetailSceneMatrix &absolute(const char *caller) const {
        if (!b.glow.absolute)
            throw std::logic_error(std::string(caller) + " on the sun glow before the camera's OnAnimate stored its "
                                                         "+0x24 (AbsoluteTransformation).");
        return *b.glow.absolute;
    }
    RetailSunGlow &glow(const char *caller) const {
        if (!b.glowOwner)
            throw std::logic_error(std::string(caller) + " on the sun glow before load step 8's createSunGlow.");
        return *b.glowOwner;
    }
    std::int32_t automaticCulling() override { return 1; }
    RetailBatchBox transformedBoundingBox() override {
        const auto box = retailBillboardTransformedBox(absolute("ISceneNode::getTransformedBoundingBox 0x272b05"),
                                                       glow("ISceneNode::getTransformedBoundingBox 0x272b05")
                                                           .billboard.boundingBox());
        RetailBatchBox out;
        out.minimum = box[0];
        out.maximum = box[1];
        return out;
    }
    RetailBatchVector absoluteTranslation() override {
        const auto &m = absolute("ISceneNode::getAbsoluteTransformation 0x272875");
        return {m[12], m[13], m[14]};
    }
    float cameraOffset() override { return 0.f; }
    std::int32_t renderingLayer() override { return glow("ISceneNode::getRenderingLayer 0x272ad5").renderingLayer; }
    std::int32_t renderVertexCount(void *) override { return -1; }
    // CBillboardSceneNode::render 0x252759: SceneManager vt+0x1c getVideoDriver (the application's), vt+0xac
    // getActiveCamera; either NULL returns (0x25278e / 0x252796). The quad (RetailIrrBillboard::render, OG-139's oracle)
    // from the node's getAbsolutePosition (vt+0xb8), the camera's getAbsolutePosition, getTarget and getUpVector and the
    // node's relative rotation (the ISceneNode ctor's: nothing rotates the glow). With a non-NULL argument (0x252c92;
    // drawAll passes the registration's data, 1): setTransform(ETS_WORLD, the GOT identity matrix) (vt+0x3c, 0x252ca4),
    // setMaterial(+0x16c) (vt+0x44, 0x252cb2), drawVertexPrimitiveList(+0x1c8, +0x258, 0, 4, 2, EVT_STANDARD,
    // EPT_TRIANGLES, EIT_16BIT, NULL) (vt+0xa8, 0x252ce0).
    void render(void *data) override {
        auto &node = glow("CBillboardSceneNode::render 0x252759");
        auto *active = b.scene.activeCamera();
        if (!active)
            return;
        if (active != b.camera.get())
            throw std::logic_error("CBillboardSceneNode::render 0x252759 under an active camera other than the "
                                   "CameraManager's (its getTarget / getUpVector have no native owner).");
        const auto &m = absolute("CBillboardSceneNode::render 0x2527a2 (getAbsolutePosition)");
        RetailIrrBillboard::RenderInput in;
        in.position = {m[12], m[13], m[14]};
        const auto camera = b.cameraAbsolutePosition("CBillboardSceneNode::render 0x252759");
        in.cameraPosition = {camera[0], camera[1], camera[2]};
        const auto &cameraNode = b.o.camera.node;
        in.cameraTarget = {cameraNode.target[0], cameraNode.target[1], cameraNode.target[2]};
        in.cameraUp = {cameraNode.up[0], cameraNode.up[1], cameraNode.up[2]};
        in.draw = data != nullptr;
        const auto result = node.billboard.render(in);
        if (!result.drawn)
            return;
        auto &driver = b.o.driver;
        driver.transforms.setTransform(RetailVideoDriverTransforms::world, retailSceneIdentity); // 0x252ca4
        RetailVideoDriverVertexDraw draw;
        draw.source = RetailVideoDriverVertexDraw::Source::sunGlow;
        draw.world = retailSceneIdentity;
        draw.material = node.billboard.material();
        draw.vertices.assign(node.billboard.vertices().begin(), node.billboard.vertices().end());
        draw.indices.assign(node.billboard.indices().begin(), node.billboard.indices().end());
        draw.primitiveCount = 2;
        driver.callOrder.push_back(
            {RetailVideoDriverCall::Kind::vertexDraw, static_cast<std::uint32_t>(driver.vertexDraws.size())});
        driver.vertexDraws.push_back(std::move(draw));
    }
};

// OG-396: load step 4's collada::CLightSceneNode (vtable 0x49c0b0, address point +0x1c) `index` as the scene manager's
// node. Its pass-1 registration (CSceneManager::registerNodeForRendering 0x21978c: no isCulled) reads vt+0x38
// getAbsoluteTransformation 0x272875 (the light's +0x24, RetailCityScene::lightNode) and vt+0x30 getBoundingBox
// 0x258c55 (&BBox +0x1f8, RetailCityScene::lightState) for SDistanceNodeEntry 0x2173d1; vt+0x120 culling is the
// light's +0x120. CCustomSceneManager::drawAll 0x2d87a9 never reads the +0x174 list, so render 0x2596e1 (unported:
// the driver's addDynamicLight) and the sort / transparent getters have no caller: they throw.
struct RetailWorldSessionBoundary::CityLightRenderNode final : RetailSceneRenderNode {
    RetailWorldSessionBoundary &b;
    std::size_t index;
    CityLightRenderNode(RetailWorldSessionBoundary &boundary, std::size_t i) : b(boundary), index(i) {}
    std::string where() const { return "load step 4's city light " + std::to_string(index); }
    RetailCityScene &city(const char *caller) const {
        if (!b.city)
            throw std::logic_error(std::string(caller) + " on " + where() + " without the session's city scene.");
        return *b.city;
    }
    std::int32_t automaticCulling() override {
        return city("ISceneNode::getAutomaticCulling 0x272a39").lightState(index).automaticCulling;
    }
    RetailBatchVector absoluteTranslation() override {
        const auto node = city("ISceneNode::getAbsoluteTransformation 0x272875").lightNode(index);
        if (!node.absolute)
            throw std::logic_error("ISceneNode::getAbsoluteTransformation 0x272875 (SDistanceNodeEntry 0x2173d1) on " +
                                   where() + ": its +0x24 is not definitely known.");
        const auto &m = *node.absolute;
        return {m[12], m[13], m[14]};
    }
    RetailBatchBox boundingBox() override {
        return city("irr::scene::CLightSceneNode::getBoundingBox 0x258c55").lightState(index).box;
    }
    float cameraOffset() override {
        throw std::logic_error("ISceneNode::getCameraOffset (vt+0xe8) on " + where() +
                               ": no light-pass caller (drawAll never reads +0x174).");
    }
    std::int32_t renderingLayer() override {
        throw std::logic_error("ISceneNode::getRenderingLayer (vt+0xf0) on " + where() +
                               ": no light-pass caller (drawAll never reads +0x174).");
    }
    std::int32_t renderVertexCount(void *) override {
        throw std::logic_error("ISceneNode::getRenderVertexCount on " + where() +
                               ": no light-pass caller (drawAll never reads +0x174).");
    }
    void render(void *) override {
        throw std::logic_error("irr::scene::CLightSceneNode::render 0x2596e1 (the driver's addDynamicLight) on " + where() +
                               ": not ported; CCustomSceneManager::drawAll 0x2d87a9 never renders the +0x174 list.");
    }
};

namespace {
// OG-391: the SMaterial words (RetailBatchMaterial, SMaterial::operator<'s image) of a node's SMaterial held as a
// RetailBillboardMaterial: word0, the type, the four texture-layer words, flags +0x28, the colours and the hash dirty
// mask; the other words keep the SMaterial ctor's values (RetailBatchMaterial's defaults: no texture matrices, +0x2c 3,
// +0x40 1.0). The layers hold video driver textures (RetailVideoDriverTextures identities); OG-535: their words are
// those textures' session identities (RetailTextureIdentities::driverTexture), standing for the original's ITexture
// pointers as every other SMaterial's in the session.
RetailBatchMaterial retailBillboardMaterialWords(const RetailBillboardMaterial &material,
                                                RetailTextureIdentities &textures) {
    RetailBatchMaterial m;
    m.word0 = material.state.vertexColorControl;
    m.type = material.type;
    for (std::size_t i = 0; i < 4; ++i) // OG-535: the driver texture's session identity
        m.texture[i] = textures.driverTexture(material.textures[i]);
    m.flags = material.state.flags;
    m.ambient = material.state.ambient;
    m.emissive = material.state.emissive;
    m.specular = material.state.specular;
    m.diffuse = material.state.diffuse;
    m.dirty = material.state.dirtyFlags;
    return m;
}
} // namespace

// CCustomSceneManager::drawAll 0x2d87a9's calls outside the render lists, for the session's scene manager
// (Application::_Draw 0x2d4fe1 calls drawAll when Application +0x68 is set; OG-377).
struct RetailWorldSessionBoundary::SceneDrawAllHost final : RetailSceneDrawAllHost {
    RetailWorldSessionBoundary &b;
    explicit SceneDrawAllHost(RetailWorldSessionBoundary &boundary) : b(boundary) {}
    bool hasVideoDriver() override { return true; } // getVideoDriver (vt+0x1c): the application's driver
    void setDepthRange(float zNear, float zFar) override {
        // CCommonGLDriver::setDepthRange 0x2c50d9 (vt+0x1c8; COpenGLESDriver vtable 0x4a5268, address point +0xc):
        // flush (vt+0x1d8, OG-381: the dynamic CBatchBuffer's owner) then glDepthRangef(zNear, zFar)
        // (RetailVideoDriverDepthRange).
        b.o.driver.dynamicBatch.flush();
        auto &range = b.o.driver.depthRange;
        range.zNear = zNear;
        range.zFar = zFar;
        ++range.calls;
        b.o.driver.callOrder.push_back({RetailVideoDriverCall::Kind::depthRange, 0, zNear, zFar});
    }
    void setOption(std::uint32_t option, bool value) override {
        // CCommonGLDriver::setOption 0x2c5a51 (vt+0x1d4) on the application's option word.
        b.driverSetOption(option, value, "CCustomSceneManager::drawAll 0x2d8810");
    }
    [[noreturn]] void drawStencilShadow(bool, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t) override {
        throw std::logic_error("COpenGLESDriver::drawStencilShadow 0x2d0885 (CCustomSceneManager::drawAll 0x2d89da): no "
                               "native stencil shadow owner.");
    }
    void registerSceneNodes(RetailSceneManager &manager) override {
        if (&manager != &b.scene)
            throw std::logic_error("CCustomSceneManager::OnRegisterSceneNode 0x2d7a59 on a manager other than the "
                                   "session's.");
        b.registerSceneNodes();
    }
    std::int32_t windowWidth() override {
        if (!b.o.windowWidth)
            throw std::logic_error("sWindowWidth 0x4b538c (CCustomSceneManager::drawAll 0x2d88dc): no surface width was "
                                   "lent to the session boundary.");
        return *b.o.windowWidth;
    }
    RetailBatchMaterial actorMaterialWords(const RetailActorMaterial &material) override { // OG-515
        return b.actorMaterialWords(material);
    }
};

namespace {
// getRelativeTransformation 0x2738b1 of a node at `position` with ISceneNode's zero rotation and unit scale (the
// camera, the trail mesh node): recomposed, its definitelyIdentity byte clear.
RetailSceneMatrix retailRootChildRelative(const std::array<float, 3> &position) {
    CityNode node{};
    node.translation = position;
    node.rotation = {0.f, 0.f, 0.f, 1.f};
    node.scale = {1.f, 1.f, 1.f};
    return retailSceneRelative(node);
}
} // namespace

// OG-651: Trail::CreateMeshSceneNode's irr::scene::CMeshSceneNode (vtable 0x48b4c0) as the scene manager's node. +0x120
// is the EAC_OFF CreateMeshSceneNode sets, so the pass-4 / pass-6 isCulled call never culls it. getCameraOffset +0x140
// and getRenderingLayer +0x144 are the ISceneNode ctor's 0, getRenderVertexCount is ISceneNode's -1 (0x2172fd).
struct RetailWorldSessionBoundary::TrailRenderNode final : RetailSceneRenderNode {
    RetailWorldSessionBoundary &b;
    std::size_t index;
    TrailRenderNode(RetailWorldSessionBoundary &boundary, std::size_t i) : b(boundary), index(i) {}
    const RetailTrailMeshNode &node() const { return b.trails.at(index); }
    // +0x24: the root walk's (RootChild::onAnimate), or the ISceneNode ctor's before the first visible one.
    RetailSceneMatrix absolute() const {
        return node().absolute.value_or(retailRootChildRelative({0.f, 0.f, 0.f}));
    }
    // 0x259d62 / 0x25a664: getMaterialRenderer(Materials[0].MaterialType) (vt+0x154), then renderer && isTransparent().
    bool transparent(const char *caller) const {
        const auto *renderers = b.scene.materialRenderers();
        if (!renderers)
            throw std::logic_error(std::string(caller) + " on a Trail mesh node: the session's scene manager has no "
                                                         "material renderers (getMaterialRenderer vt+0x154).");
        const auto *renderer = renderers->getMaterialRenderer(node().material.type);
        return renderer && renderer->record().transparent;
    }
    std::int32_t automaticCulling() override { return static_cast<std::int32_t>(node().automaticCulling); }
    RetailBatchVector absoluteTranslation() override {
        const auto m = absolute();
        return {m[12], m[13], m[14]};
    }
    float cameraOffset() override { return 0.f; }
    std::int32_t renderingLayer() override { return 0; }
    std::int32_t renderVertexCount(void *) override { return -1; }
    // CMeshSceneNode::render 0x25a551. The driver and the mesh are never NULL here. isTransparentPass is
    // getSceneNodeRenderPass() (vt+0x124) == ESNRP_TRANSPARENT (6). setTransform(ETS_WORLD, +0x24) (vt+0x3c), then the
    // one mesh buffer when its material's transparency is the pass's: setMaterial(Materials[0]) (vt+0x44) and
    // drawMeshBuffer (vt+0xe4), then setTransform(ETS_WORLD, +0x24) again (0x25a71c). DebugDataVisible is the ctor's 0.
    // PassCount and Box are written and never read for this node.
    void render(void *) override {
        const bool transparentPass = b.scene.currentRenderPass() == RetailSceneRenderPass::transparent;
        const auto world = absolute();
        auto &driver = b.o.driver;
        driver.transforms.setTransform(RetailVideoDriverTransforms::world, world);
        if (transparent("irr::scene::CMeshSceneNode::render 0x25a551") == transparentPass) {
            auto draw = retailTrailVertexDraw(node(), world);
            driver.callOrder.push_back(
                {RetailVideoDriverCall::Kind::vertexDraw, static_cast<std::uint32_t>(driver.vertexDraws.size())});
            driver.vertexDraws.push_back(std::move(draw));
        }
        driver.transforms.setTransform(RetailVideoDriverTransforms::world, world);
    }
};

// ---------------------------------------------------------------- the root children (OG-366)
// A root child this boundary owns, as RetailActorGraph's root Children list holds it. Each method is that node's
// own virtual (vtable slots from libsanangeles.so: OnAnimate vt+0x14, OnRegisterSceneNode vt+0x10, getType
// vt+0xd4; SCENE_MANAGER.md "The root's Children").
struct RetailWorldSessionBoundary::RootChild final : RetailSceneRootChild {
    RetailWorldSessionBoundary &b;
    RetailSessionRootChild kind;
    std::size_t index;
    RootChild(RetailWorldSessionBoundary &boundary, RetailSessionRootChild k, std::size_t i)
        : b(boundary), kind(k), index(i) {}
    RetailCityScene::RootParent rootParent() const;
    RetailSceneMatrix underRoot(const RetailSceneMatrix &relative) const;
    void cameraOnAnimate(std::uint32_t timeMs);

    void onAnimate(std::uint32_t timeMs) override {
        switch (kind) {
        case RetailSessionRootChild::cityNode:
            // CEmptySceneNode (vtable 0x48aa80) keeps ISceneNode::OnAnimate 0x273335; its subtree's node classes
            // are RetailCityScene's (retail_visibility.h).
            b.city->animateCity(timeMs, rootParent());
            return;
        case RetailSessionRootChild::cityLight:
            // collada::CLightSceneNode (vtable 0x49c0b0) keeps ISceneNode::OnAnimate 0x273335.
            b.city->animateLight(index, timeMs, rootParent());
            return;
        case RetailSessionRootChild::cityBillboard:
            // CustomBillboardSceneNode::OnAnimate 0x2f800d (or a DefaultFactory root's ISceneNode::OnAnimate).
            // A visible one reads CameraManager::getInstance()->getCamera() (0x2f8030): its getAbsolutePosition
            // (vt+0xb8, the camera's stored +0x24 translation) and getTarget (vt+0x11c, CCameraSceneNode::getTarget
            // 0x25627d: +0x150).
            b.city->animateBillboardRoot(index, timeMs, rootParent(), *b.cityVisibility, [this] {
                if (!b.cameraNode)
                    throw std::logic_error("CustomBillboardSceneNode::OnAnimate 0x2f800d (CameraManager::getInstance "
                                           "0x2f8030) of a visible city billboard before load step 5: the original "
                                           "constructs the CameraManager, adding its camera to the root during the "
                                           "root walk; not composed.");
                const auto &abs = *b.cameraStored;
                RetailCityScene::BillboardCamera view;
                view.position = {abs[12], abs[13], abs[14]};
                view.target = {b.o.camera.node.target[0], b.o.camera.node.target[1], b.o.camera.node.target[2]};
                return view;
            });
            return;
        case RetailSessionRootChild::camera:
            cameraOnAnimate(timeMs);
            return;
        case RetailSessionRootChild::skyBox:
            // CustomSkyBoxSceneNode (vtable 0x4aa988) keeps ISceneNode::OnAnimate 0x273335: visible (nothing hides
            // it), no option, no animators, no children; updateAbsolutePosition (0x273141) recomputes from the
            // root and the setRotation relative, both fixed after step 7: the stored value is always this one.
            b.sky->absolute = underRoot(b.sky->relative);
            return;
        case RetailSessionRootChild::sunGlowBillboard:
            throw std::logic_error("ISceneNode::OnAnimate 0x273335 on load step 8's sun glow CBillboardSceneNode (vtable "
                                   "0x486fd0) while a root child: its ISceneNode state is not held natively.");
        case RetailSessionRootChild::trailMesh: {
            // CMeshSceneNode (vtable 0x48b4c0) keeps ISceneNode::OnAnimate 0x273335: 0x27333a..0x273344 return at
            // once while +0x12c (isVisible; the root is visible) is clear. Trail::CreateMeshSceneNode leaves it
            // hidden; RetailTrail::visible() is the node's setVisible state.
            auto &node = b.trails.at(index);
            if (!node.trail->visible())
                return;
            // Visible: option 0 (nothing sets one on the node), no animators (CreateMeshSceneNode adds none), then
            // updateAbsolutePosition (0x273141) under the root, no children; flags &= ~0x40.
            node.absolute = underRoot(retailRootChildRelative({0.f, 0.f, 0.f}));
            return;
        }
        case RetailSessionRootChild::bulletManager:
            (void)timeMs;
            b.bulletManagerOnAnimate(); // BulletTraceManager::OnAnimate 0x2f064d (vtable 0x4a9d48; the time is unused)
            return;
        case RetailSessionRootChild::batchGrid: {
            // OG-381: CBatchGridSceneNode keeps ISceneNode::OnAnimate 0x273335 (vtable slot vt+0x14): +0x12c (the
            // compile's setVisible(1), drawAll's setVisible(true)); no option, no animators (compileBatch adds none),
            // updateAbsolutePosition 0x273141 under the root with the ISceneNode ctor's relative (position (0, 0, 0),
            // no rotation, unit scale: nothing moves the node), so every recompute stores the same value; no children.
            auto &grid = *b.gridNode;
            if (!grid.visible)
                return;
            grid.absolute = underRoot(retailRootChildRelative({0.f, 0.f, 0.f}));
            return;
        }
        }
        throw std::logic_error("Unknown RetailSessionRootChild.");
    }

    Collected collect() override {
        // CSceneManager::collectAllNodes 0x219535: listed unless getType is 'emty' / 'dmmy' / 'daen' / 'smgr'; the
        // +0x3c0 list when getAnimators is not empty; then the children.
        switch (kind) {
        case RetailSessionRootChild::cityNode:
            // 'emty' (CEmptySceneNode::getType 0x2587b9) is not listed itself; its descendants (the parts' nodes,
            // RetailCityScene) are: this entry stands for their entries in both lists, whatever their count.
            return {true, true};
        case RetailSessionRootChild::cityLight:
            // 'lght' (CLightSceneNode::getType 0x258c3d) is listed. The light's own subtree (the reparent moves it)
            // has no animators (constructScene adds none to a city node) and lists its listable descendants.
            return {true, b.city->lightListsNodes(index)};
        case RetailSessionRootChild::cityBillboard:
            // A CustomBillboardSceneNode ('daer') or a DefaultFactory collada::CSceneNode ('daen') root: the
            // subtree's listable nodes; no animators.
            return {true, b.city->billboardListsNodes(index)};
        case RetailSessionRootChild::camera:
            if (b.glow.cameraChild)
                throw std::logic_error("CSceneManager::collectAllNodes 0x219535 below the CameraManager camera: its "
                                       "child, the sun glow billboard (camera addChild 0x2e019e), has no native entry.");
            return {true, false}; // 'cam_' (CCameraSceneNode::getType 0x256255)
        case RetailSessionRootChild::skyBox:           // 'sky_' (0x2f8479)
        case RetailSessionRootChild::sunGlowBillboard: // 'bill' (0x251f25)
        case RetailSessionRootChild::trailMesh:        // 'mesh' (0x259b41)
        case RetailSessionRootChild::bulletManager:    // 'unkn' (ISceneNode::getType 0x272a99)
        case RetailSessionRootChild::batchGrid:        // OG-381: 'bgsn' (CBatchGridSceneNode::getType 0x2d6e2d)
            return {true, false}; // no animators, no children (the ctors and the load add none)
        }
        throw std::logic_error("Unknown RetailSessionRootChild.");
    }

    void onRegisterSceneNode() override {
        switch (kind) {
        case RetailSessionRootChild::cityNode:
            throw std::logic_error("CCustomSceneManager::OnRegisterSceneNode 0x2d7a59 over the city parts' collected nodes "
                                   "(GS3DStuff::loadCityPart 0x2df1f5; CColladaMeshSceneNode::OnRegisterSceneNode "
                                   "0x2a2a09, collada::CParticleSystemSceneNode 0x2a6261, CustomBillboardSceneNode): "
                                   "they are not live scene nodes natively.");
        case RetailSessionRootChild::cityLight: {
            // OG-396: CLightSceneNode::OnRegisterSceneNode 0x259335 (a collectAllNodes snapshot entry: identity 0).
            const auto &nodes = b.o.graph.collectedNodes();
            std::size_t entry = 0;
            while (entry < nodes.size() && nodes[entry]->rootChild() != this)
                ++entry;
            b.cityLightOnRegisterSceneNode(index, 0, entry, nodes.size());
            return;
        }
        case RetailSessionRootChild::cityBillboard:
            throw std::logic_error("CustomBillboardSceneNode::OnRegisterSceneNode (CCustomSceneManager::"
                                   "OnRegisterSceneNode 0x2d7a8a) on load step 4's billboard root " +
                                   std::to_string(index) + ": its registration has no native RetailSceneRenderNode.");
        case RetailSessionRootChild::camera:
            // CCameraSceneNode::OnRegisterSceneNode 0x256fbd (after drawAll's own call: the pass-0 registration is
            // rejected, the node being listed already, 0x219750).
            b.cameraOnRegisterSceneNode();
            return;
        case RetailSessionRootChild::skyBox:
            b.skyBoxOnRegisterSceneNode(0); // OG-387: CustomSkyBoxSceneNode::OnRegisterSceneNode 0x2f8495
            return;
        case RetailSessionRootChild::sunGlowBillboard:
            throw std::logic_error("irr::scene::CBillboardSceneNode::OnRegisterSceneNode 0x2521f1 on the sun glow "
                                   "billboard: no native RetailSceneRenderNode.");
        case RetailSessionRootChild::trailMesh:
            b.trailOnRegisterSceneNode(index, 0); // OG-651: CMeshSceneNode::OnRegisterSceneNode 0x259c31
            return;
        case RetailSessionRootChild::bulletManager:
            b.bulletManagerOnRegisterSceneNode(); // BulletTraceManager::OnRegisterSceneNode 0x2f035d
            return;
        case RetailSessionRootChild::batchGrid:
            b.batchGridOnRegisterSceneNode(); // OG-381: CBatchGridSceneNode::OnRegisterSceneNode 0x2da2e1
            return;
        }
        throw std::logic_error("Unknown RetailSessionRootChild.");
    }
};

RetailCityScene::RootParent RetailWorldSessionBoundary::RootChild::rootParent() const {
    // The root (RetailActorGraph::root) during its walk: its stored +0x24, flags 0x40 (set by its own
    // updateAbsolutePosition before the children, cleared after) and the absolute's definitelyIdentity byte.
    const auto &root = b.o.graph.root();
    RetailCityScene::RootParent parent;
    parent.absolute = root.absolute();
    parent.changed = (root.transformFlags() & 0x40u) != 0;
    parent.identity = root.absoluteIdentityHint();
    return parent;
}

RetailSceneMatrix RetailWorldSessionBoundary::RootChild::underRoot(const RetailSceneMatrix &relative) const {
    // updateAbsolutePosition 0x273141 of a root child: CMatrix4::mult34 0x272c0d (root absolute, relative); a
    // flagged root copies the relative. Every caller's relative is recomposed (its byte clear).
    const auto &root = b.o.graph.root();
    return root.absoluteIdentityHint() ? relative : retailSceneMultiply(root.absolute(), relative);
}

void RetailWorldSessionBoundary::RootChild::cameraOnAnimate(std::uint32_t timeMs) {
    (void)timeMs; // no animators reach the camera (the CameraManager ctor adds none)
    // CCameraSceneNode (vtable 0x489040) keeps ISceneNode::OnAnimate 0x273335. +0x12c: nothing hides the
    // CameraManager camera; option 0. updateAbsolutePosition 0x273141 recomputes when the root's flags have 0x40
    // or its own have a dirty bit; every camera move is setPosition (vt+0xb4, flags |= 0x20), so the stored
    // value is the root's absolute times the position's relative whenever it recomputes, and unchanged
    // (the same value) otherwise.
    b.cameraStored = underRoot(retailRootChildRelative(b.o.camera.node.position));
    // The children in addChild order: the sky box's sun billboard (step 7's CustomSkyBoxSceneNode ctor, hidden:
    // CBillboardSceneNode keeps ISceneNode::OnAnimate, which returns at +0x12c), then the sun glow (step 8).
    if (b.sky && b.sky->sky->sunVisible())
        throw std::logic_error("ISceneNode::OnAnimate 0x273335 of a visible sky-box sun billboard (the sky ctor hides "
                               "it).");
    if (b.glow.cameraChild) {
        // The glow (CBillboardSceneNode, base OnAnimate): visible (step 8), no option, no animators, no children;
        // setPosition at step 8 dirties it and the camera's 0x40 follows every camera recompute, so its stored
        // value is retailCameraChildAbsolute of the camera's.
        if (!b.glow.glow->visible)
            return;
        b.glow.absolute = retailCameraChildAbsolute(*b.cameraStored, b.glow.glow->position);
    }
}

// OG-397: the application's video driver as an actor node's SceneManager driver: CColladaMeshSceneNode::render 0x2a2f5d
// (retailActorSceneNodeRender over retailColladaMeshRender) records setTransform(ETS_WORLD, +0x24) into the driver's
// transforms, and its setMaterial / drawMeshBuffer pair as one RetailVideoDriverMeshDraw.
struct RetailWorldSessionBoundary::ActorMeshDriver final : RetailActorSceneRenderNode::Renderer, RetailActorMeshDriver {
    RetailWorldSessionBoundary &b;
    std::optional<RetailSceneMatrix> world;
    const RetailActorMaterial *material = nullptr;
    explicit ActorMeshDriver(RetailWorldSessionBoundary &boundary) : b(boundary) {}
    void render(RetailActorSceneNode &node, void *data) override {
        // OG-402 review: a skin render holds its scene's composition for that render only. This driver lives as long as
        // the boundary: a reference kept past the render would hold the scene beyond its pool's SceneNodeManager::
        // tearDown 0x3221ad (or its owner's release).
        struct Release {
            std::shared_ptr<RetailActorDeformationPipeline> &held;
            ~Release() { held.reset(); }
        } release{pipeline};
        retailActorSceneNodeRender(node, data, *this);
    }
    void setTransform(const RetailSceneMatrix &matrix) override {
        b.o.driver.transforms.setTransform(RetailVideoDriverTransforms::world, matrix); // 0x2a3004
        world = matrix;
    }
    void setMaterial(const RetailActorMaterial &value) override { material = &value; } // 0x2a3034
    void drawMeshBuffer(RetailActorSceneNode &node, std::size_t buffer) override {      // 0x2a3040
        if (!world || !material)
            throw std::logic_error("CColladaMeshSceneNode::render 0x2a3040 drawMeshBuffer before its setTransform / "
                                   "setMaterial.");
        RetailVideoDriverMeshDraw draw;
        draw.source = RetailVideoDriverMeshDraw::Source::actorMesh;
        draw.actor = &node;
        draw.mesh = &node.mesh()->geometry();
        draw.buffer = buffer;
        draw.world = *world;
        draw.actorMaterial = material;
        b.o.driver.callOrder.push_back(
            {RetailVideoDriverCall::Kind::meshDraw, static_cast<std::uint32_t>(b.o.driver.meshDraws.size())});
        b.o.driver.meshDraws.push_back(std::move(draw));
    }
    // OG-402: CSkinnedMeshSceneNode::render 0x2b26c9's drawMeshBuffer (0x2b2772) of the skin's proxy buffer.
    void drawSkinMeshBuffer(RetailActorSceneNode &node, std::size_t buffer, const RetailDeformationView &view,
                            std::uint32_t) override {
        if (!world || !material)
            throw std::logic_error("irr::collada::CSkinnedMeshSceneNode::render 0x2b2772 drawMeshBuffer before its "
                                   "setTransform / setMaterial.");
        // OG-402 review: a proxy buffer with no current position stream (a disabled skin over a deferred, unprepared
        // source) has nothing a consumer can draw; the switch-off list stops on it too (Builder::skinned).
        if (!view.positionsPresent())
            throw std::logic_error("irr::collada::CSkinnedMeshSceneNode::render 0x2b2772 on actor skin node '" +
                                   node.uid() + "': its CMeshBufferProxy has no current position stream.");
        RetailVideoDriverMeshDraw draw;
        draw.source = RetailVideoDriverMeshDraw::Source::actorSkin;
        draw.actor = &node;
        draw.mesh = &view.geometry();
        draw.buffer = buffer;
        draw.world = *world;
        draw.actorMaterial = material;
        draw.skinBuffer = view;
        // OG-286c: the skin's drawMeshBuffer is a driver call like the ordinary node's, so it takes its place in the
        // call order (OG-402 recorded the row without it, so a consumer could not place it).
        b.o.driver.callOrder.push_back(
            {RetailVideoDriverCall::Kind::meshDraw, static_cast<std::uint32_t>(b.o.driver.meshDraws.size())});
        b.o.driver.meshDraws.push_back(std::move(draw));
    }
    // OG-663: collada::CParticleSystemSceneNode::render 0x2ab179: getActiveCamera (vt+0xac), its getViewFrustum
    // (vt+0x150) +0x84.
    std::optional<RetailSceneMatrix> activeCameraView(const RetailActorSceneNode &) override {
        auto *active = b.scene.activeCamera();
        if (!active)
            return std::nullopt;
        return active->viewFrustum().view;
    }
    void drawParticles(RetailActorSceneNode &node, std::vector<RetailParticleVertex> vertices,
                       std::vector<std::uint16_t> indices) override { // 0x2ab2a0
        if (!world || !material)
            throw std::logic_error("collada::CParticleSystemSceneNode::render 0x2ab2a0 drawVertexPrimitiveList before "
                                   "its setTransform / setMaterial.");
        RetailVideoDriverMeshDraw draw;
        draw.source = RetailVideoDriverMeshDraw::Source::actorParticles;
        draw.actor = &node;
        draw.world = *world;
        draw.actorMaterial = material;
        draw.particleVertices = std::move(vertices);
        draw.particleIndices = std::move(indices);
        b.o.driver.callOrder.push_back(
            {RetailVideoDriverCall::Kind::meshDraw, static_cast<std::uint32_t>(b.o.driver.meshDraws.size())});
        b.o.driver.meshDraws.push_back(std::move(draw));
    }
    const RetailActorDeformationPipeline &deformation(RetailActorSceneNode &node) override {
        // The skin's +0x14c CColladaSkinnedMesh: its scene's live composition, held for the render.
        pipeline = retailActorNodeDeformation(node);
        if (!pipeline)
            throw std::logic_error("irr::collada::CSkinnedMeshSceneNode::render 0x2b26c9 on actor skin node '" +
                                   node.uid() + "': its scene has no active RetailActorDeformationPipeline.");
        return *pipeline;
    }
    std::shared_ptr<RetailActorDeformationPipeline> pipeline;
};

// ---------------------------------------------------------------- the boundary
RetailWorldSessionBoundary::RetailWorldSessionBoundary(const RetailWorldSessionBoundaryOwners &owners)
    : o(owners), scene(owners.materialRenderers), bulletHost(std::make_unique<BulletHost>(*this)),
      bulletNode(std::make_unique<BulletSceneNode>(*this)), camera(std::make_unique<ActiveCamera>(*this)),
      drawAllHost(std::make_unique<SceneDrawAllHost>(*this)), cameraRender(std::make_unique<CameraRenderNode>(*this)),
      gridRender(std::make_unique<BatchGridSceneNode>(*this)), skyRender(std::make_unique<SkyBoxRenderNode>(*this)),
      glowRender(std::make_unique<SunGlowRenderNode>(*this)), actorDriver(std::make_unique<ActorMeshDriver>(*this)),
      textures(owners.files, owners.driver.textures) {
    // OG-381: the scene manager's video driver (getVideoDriver vt+0x1c) is the application's; the owners lend its
    // material renderers (getMaterialRenderer vt+0x154) to the manager's pass-3 registrations.
    // OG-400: +0x22c (the active camera) is NULL until load step 5's first CameraManager::getInstance 0x2dfee6
    // (addCameraNode): CameraManager::getInstance 0x332539 is the only constructor of the manager, and no caller of it
    // runs before that one on a first load.
    // OG-515: DIAGNOSTIC ONLY. OPENGANGSTAR_OG515_SORT_DUMP=<file> writes every drawAll heapsort whose list holds an
    // actor entry, one JSON record per line, for the og515 drawAll sort oracle (port/build/reviews/OG-515/oracle).
    // Unset in every normal run.
    char *dump = nullptr;
    std::size_t dumpLength = 0;
    if (_dupenv_s(&dump, &dumpLength, "OPENGANGSTAR_OG515_SORT_DUMP") == 0 && dump) {
        auto file = std::make_shared<std::ofstream>(dump, std::ios::binary | std::ios::trunc);
        const std::string path(dump);
        std::free(dump);
        if (!*file)
            throw std::runtime_error("OPENGANGSTAR_OG515_SORT_DUMP: could not open " + path + ".");
        auto sorts = std::make_shared<std::size_t>(0);
        scene.sortObserver = [path, file, sorts](const RetailSceneSortRecord &record) {
            const std::size_t sort = (*sorts)++;
            bool actor = false;
            for (const auto &e : record.entries)
                actor |= e.actor;
            if (!actor)
                return;
            const auto words = [](const std::optional<RetailBatchMaterial> &m) {
                if (!m)
                    return std::string("null");
                const std::array<std::uint32_t, 23> w{m->word0, m->type, m->texture[0], 0, m->texture[1], 0,
                                                      m->texture[2], 0, m->texture[3], 0, m->flags, m->word2c,
                                                      m->ambient, m->emissive, m->specular, m->word3c, m->word40,
                                                      m->words44[0], m->words44[1], m->words44[2], m->words44[3],
                                                      m->diffuse, m->dirty};
                std::string out = "[";
                for (std::size_t k = 0; k < w.size(); ++k)
                    out += (k ? "," : "") + std::to_string(w[k]);
                return out + "]";
            };
            // The texture matrices (+0x0c + 8i: NULL, or the CMatrix4's 16 floats as their bits and its +0x40
            // definitelyIdentity byte), which SMaterial::operator!= 0x20e969 compares (0x20ea46..0x20ea7c).
            const auto matrices = [](const std::optional<RetailBatchMaterial> &m) {
                if (!m)
                    return std::string("null");
                std::string out = "[";
                for (std::size_t t = 0; t < m->textureMatrix.size(); ++t) {
                    out += t ? "," : "";
                    const auto &tm = m->textureMatrix[t];
                    if (!tm) {
                        out += "null";
                        continue;
                    }
                    out += "[";
                    for (std::size_t k = 0; k < tm->m.size(); ++k) {
                        std::uint32_t bits;
                        std::memcpy(&bits, &tm->m[k], sizeof bits);
                        out += std::to_string(bits) + ",";
                    }
                    out += std::string(tm->identity ? "1" : "0") + "]";
                }
                return out + "]";
            };
            std::string out = std::string("{\"sort\":") + std::to_string(sort) + ",\"list\":\"" +
                              (record.transparent ? "transparent" : "solid") + "\",\"entries\":[";
            for (std::size_t k = 0; k < record.entries.size(); ++k) {
                const auto &e = record.entries[k];
                std::uint32_t distance;
                std::memcpy(&distance, &e.distance, sizeof distance);
                out += std::string(k ? "," : "") + "{\"actor\":" + (e.actor ? "true" : "false") +
                       ",\"vertices\":" + (e.vertices ? std::to_string(*e.vertices) : "null") +
                       ",\"distance\":" + std::to_string(distance) + ",\"layer\":" + std::to_string(e.layer) +
                       ",\"before\":" + words(e.before) + ",\"after\":" + words(e.after) +
                       ",\"matrices\":" + matrices(e.before) + "}";
            }
            out += "],\"order\":[";
            for (std::size_t k = 0; k < record.order.size(); ++k)
                out += (k ? "," : "") + std::to_string(record.order[k]);
            *file << out << "]}\n" << std::flush;
            if (!*file)
                throw std::runtime_error("OPENGANGSTAR_OG515_SORT_DUMP: could not write " + path + ".");
        };
    }
}

RetailWorldSessionBoundary::~RetailWorldSessionBoundary() {
    // The root keeps no reference natively: this boundary's root children leave the root's list with it.
    for (auto &child : rootNodes)
        o.graph.releaseRootChild(*child);
    // OG-382: the camera's projection owner (addCameraNode) leaves with the session.
    if (cameraNode)
        o.camera.node.recalculateProjectionMatrix = nullptr;
    // OG-397 review: the mesh draw records borrow this session's nodes, meshes and materials, and the driver they sit
    // on is the application's (it outlives the session): untaken records leave with the session, not dangling.
    o.driver.meshDraws.clear();
    o.driver.callOrder.clear(); // OG-286b: it indexes the session's bullet trace draws too
}

RetailWorldSessionBoundary::RootChild &RetailWorldSessionBoundary::addRootChild(RetailSessionRootChild kind,
                                                                                std::size_t index) {
    rootNodes.push_back(std::make_unique<RootChild>(*this, kind, index));
    auto &child = *rootNodes.back();
    try {
        o.graph.addRootChild(child); // root addChild (vt+0x6c): appended to the root's Children list
    } catch (...) {
        rootNodes.pop_back();
        throw;
    }
    return child;
}

std::vector<std::pair<RetailSessionRootChild, std::size_t>> RetailWorldSessionBoundary::rootChildren() const {
    std::vector<std::pair<RetailSessionRootChild, std::size_t>> out;
    for (const auto *entry : o.graph.root().children())
        for (const auto &child : rootNodes)
            if (entry->rootChild() == child.get())
                out.emplace_back(child->kind, child->index);
    return out;
}

void RetailWorldSessionBoundary::addCityNode(RetailCityScene &scene) {
    if (cityNode)
        throw std::logic_error("GS3DStuff::loadCityPart 0x2df1f5 added a second city node (city was not NULL).");
    if (!scene.hasCityNode())
        throw std::logic_error("GS3DStuff::loadCityPart 0x2df2c8: the city scene has no city node.");
    city = &scene;
    cityNode = &addRootChild(RetailSessionRootChild::cityNode, 0); // addEmptySceneNode(NULL, -1) 0x2df2c8
}

void RetailWorldSessionBoundary::buildCityRoot(RetailCityScene &scene, const RetailVisibilityHost &visibility) {
    if (!cityNode)
        throw std::logic_error("GS3DStuff::load step 4 before step 3's city node.");
    if (&scene != city)
        throw std::logic_error("GS3DStuff::load step 4 over a city scene other than step 3's.");
    if (batchRoot)
        throw std::logic_error("GS3DStuff::load step 4 ran twice (setBatchRoot).");
    cityVisibility = &visibility;
    // 0x2dfd2a..0x2dfd78: per light, getParent, root addChild 0x2dfd50, CleanParents(parent) 0x2dfd58,
    // setRelativeTransformation(getAbsoluteTransformation()) (RetailCityScene::buildWorld holds the node side).
    for (std::size_t i = 0; i < scene.lightCount(); ++i) {
        addRootChild(RetailSessionRootChild::cityLight, i);
        lightRenders.push_back(std::make_unique<CityLightRenderNode>(*this, i)); // OG-396
    }
    // new OctTreeAABB(city, 20): BuildRootNodes 0x2dbbc9's billboard roots, root addChild 0x2dbda8 in its preorder.
    for (std::size_t i = 0; i < scene.billboardRootCount(); ++i)
        addRootChild(RetailSessionRootChild::cityBillboard, i);
    batchRoot = true;         // setBatchRoot(city) 0x2dfde4 (CCustomSceneManager +0x3ec, setBatchRoot 0x2d6dd9)
    o.graph.collectAllNodes(); // CSceneManager::collectAllNodes() 0x2dfdf4 (+0x3d4 dirty: rebuilt)
}

bool RetailWorldSessionBoundary::releaseCompiledCity() {
    if (!batchRoot)
        throw std::logic_error("CCustomSceneManager::compileBatch before load step 4's setBatchRoot.");
    if (city->cityNode().attached)
        return false;
    // ISceneNode::remove (vt+0x78): the root's removeChild 0x2731f5 (the collectAllNodes snapshot keeps its
    // entries: the game's manager never recollects).
    return o.graph.removeRootChild(*cityNode);
}

void RetailWorldSessionBoundary::compileDrawAllRegisterLights() {
    const char *const where = "CCustomSceneManager::drawAll 0x2d87a9 (load step 4's compileBatch 0x2d94c5)";
    if (!batchRoot || !city)
        throw std::logic_error(std::string(where) + " before load step 4's setBatchRoot / collectAllNodes.");
    if (renderableCleared)
        throw std::logic_error(std::string(where) + " after load step 4's renderable clear (0x2dfe18).");
    // 0x2d881c..0x2d8820: +0x230 = (0, 0, 0); 0x2d8826..0x2d882c: +0x22c NULL skips the camera's OnRegisterSceneNode
    // (vt+0x10) and getAbsolutePosition (vt+0xb8).
    if (scene.activeCamera())
        throw std::logic_error(std::string(where) + ": an active camera (+0x22c) at load step 4; its OnRegisterSceneNode "
                                                    "0x2d8832 during the compile is not ported.");
    scene.setCameraWorldPosition({0.f, 0.f, 0.f});
    // 0x2d8858 vt+0x188: CCustomSceneManager::OnRegisterSceneNode 0x2d7a59 skips +0x3d8 while compiling and walks
    // +0x3ac (the collectAllNodes snapshot), rereading its count each iteration.
    const auto &nodes = o.graph.collectedNodes();
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        auto *child = dynamic_cast<RootChild *>(nodes[i]->rootChild());
        if (!child)
            throw std::logic_error(std::string(where) + ": collectAllNodes snapshot entry " + std::to_string(i) +
                                   " is not a city node, light or billboard root; its OnRegisterSceneNode during the "
                                   "compile is not ported.");
        switch (child->kind) {
        case RetailSessionRootChild::cityLight:
            cityLightOnRegisterSceneNode(child->index, 0, i, nodes.size()); // 0x259335
            break;
        case RetailSessionRootChild::cityNode:      // the city parts' nodes: RetailBatchGrid's compile
        case RetailSessionRootChild::cityBillboard: // the billboard subtrees: RetailBatchGrid's compile (none visible)
            break;
        default:
            throw std::logic_error(std::string(where) + ": collectAllNodes snapshot entry " + std::to_string(i) +
                                   " is a root child load step 4 does not add; its OnRegisterSceneNode during the "
                                   "compile is not ported.");
        }
    }
}

void RetailWorldSessionBoundary::addCameraNode() {
    if (cameraNode)
        return; // CameraManager::getInstance after the first: the singleton exists, nothing is added
    // OG-382: the root addChild 0x218a7e's setParent 0x273414 finds the camera's SceneManager (+0x118, NULL from the
    // ctor) different from the root's and calls setSceneManager 0x2727c9 (GOT 0x4b422c), whose vt+0x104 is
    // CCameraSceneNode::onChangedSceneManager 0x257169: +0x16c = (float)width / (float)height of the driver's
    // getCurrentRenderTargetSize (vt+0xf4; 0x25718e / 0x25719e __aeabi_i2f, 0x2571a6 __aeabi_fdiv), then
    // recalculateProjectionMatrix (vt+0x164) and recalculateViewArea 0x256e3d. The ctor's own recalculation
    // (0x25746a, aspect 4/3, no scene manager yet) is overwritten by it. That recalculateViewArea's ViewArea is not
    // kept (cameraViewFrustum() stays unset until the first OnRegisterSceneNode, OG-369; no ported reader runs between
    // load step 5 and the first drawAll).
    const char *const changed = "CCameraSceneNode::onChangedSceneManager 0x257169";
    if (!o.screenDimensions)
        throw std::logic_error(std::string(changed) + ": no getCurrentRenderTargetSize (vt+0xf4) owner for the camera "
                                                      "aspect (+0x16c).");
    const auto screen = o.screenDimensions();
    if (screen[0] <= 0 || screen[1] <= 0)
        throw std::logic_error(std::string(changed) + ": screen " + std::to_string(screen[0]) + "x" +
                               std::to_string(screen[1]) + " has no camera aspect.");
    cameraNode = &addRootChild(RetailSessionRootChild::camera, 0);
    // OG-400: then setActiveCamera (vt+0xb0, 0x218a9a, unconditional): +0x22c is this camera from here on.
    scene.setActiveCamera(camera.get());
    // CCameraSceneNode(int, position (0,0,0), lookat) 0x257270 (addCameraSceneNode 0x218a72, parentless): the
    // ISceneNode ctor's updateAbsolutePosition memcpy of the recomposed relative; the root addChild 0x218a7e
    // then sets 0x80. The value until the camera's first OnAnimate.
    cameraStored = retailRootChildRelative(RetailCameraNode{}.position);
    projection.emplace();
    projection->aspect = static_cast<float>(screen[0]) / static_cast<float>(screen[1]);
    // From here the node's setNearValue / setFarValue / setFOV recalculate the projection this boundary keeps
    // (vt+0x164). CameraManager's ctor 0x3323d1 setters (near 50, far 8000, FOV 0x3f5f66f3), in the same getInstance,
    // are the values RetailCameraNode starts with; their recalculations repeat this one's inputs and orientation.
    o.camera.node.recalculateProjectionMatrix = [this] { recalculateCameraProjection(); };
    recalculateCameraProjection();
}

void RetailWorldSessionBoundary::recalculateCameraProjection() {
    // CCameraSceneNode::recalculateProjectionMatrix 0x25696d: isOrthogonal (vt+0x15c) is the ICameraSceneNode ctor's
    // 0 (+0x14c, 0x257252; the CameraManager camera never gets setProjectionMatrix), so the perspective branch
    // (0x256a06..0x256a2e: buildProjectionMatrixPerspectiveFovLH(+0x168, +0x16c, +0x170, +0x174) into +0x284; 0x256984
    // is the orthogonal branch). SceneManager
    // (+0x118) is set: getVideoDriver, +0x2c4 = 0, Orientation3DProjectionTransform(+0x284, getOrientation3D())
    // (vt+0x1ac / vt+0x1a8). Then setTransformState(ViewArea, ETS_PROJECTION) (0x256a00), whose VIEW_PROJECTION the
    // next OnRegisterSceneNode's setTransformState(ETS_VIEW) recomputes before any read.
    const auto &node = o.camera.node;
    projection->orientation3D = o.driver.orientation.orientation3D;
    projection->matrix = retailCameraProjection(node.fov, projection->aspect, node.nearValue, node.farValue,
                                                projection->orientation3D);
    ++projection->recalculations;
}


void RetailWorldSessionBoundary::registerSceneNodes() {
    // CCustomSceneManager::OnRegisterSceneNode 0x2d7a59: the batch grid node (+0x3d8, compileBatch's) when set and
    // not compiling (+0x3ea; compileBatch is RetailBatchGrid's ctor, never under a drawAll here): its vt+0x10
    // (0x2d7ab6), then setVisible(!isCompiling) (vt+0x50, 0x2d7ad6: true); then every node of the collectAllNodes list
    // (+0x3ac, read by index against its count each iteration), vt+0x10; then, the node still set and not compiling,
    // setVisible(true) (0x2d7aaa). Until load step 4's clear (clearRenderableList) the list is the collectAllNodes
    // snapshot (taken before compileBatch: it does not list the grid node), which only the compile drawAll walks in the
    // original (RetailBatchGrid's); OG-387: from the clear on it is GS3DStuff::updateVisibility's renderable list.
    registered.clear();
    pruneActorRenders();
    registering = true;
    struct Done {
        bool &flag;
        ~Done() { flag = false; }
    } done{registering};
    if (gridNode) {
        batchGridOnRegisterSceneNode();
        gridNode->visible = true; // ISceneNode::setVisible 0x27305d: the node has no children to notify
    }
    if (!renderableCleared) {
        const auto &nodes = o.graph.collectedNodes();
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            auto *child = nodes[i]->rootChild();
            // OG-390: an actor node's own vt+0x10 (retailActorOnRegisterSceneNode).
            if (!child)
                actorOnRegisterSceneNode(*nodes[i], 0);
            else
                child->onRegisterSceneNode();
        }
    } else {
        // OG-387: +0x3ac is updateVisibility's list: empty until load step 6's pass first runs (GS3DStuff::update),
        // then that pass's entries in push order. The loop rereads the count each iteration; no registration here
        // changes the list.
        if (!o.renderableNodes)
            throw std::logic_error("CCustomSceneManager::OnRegisterSceneNode 0x2d7a59: no GS3DStuff::updateVisibility "
                                   "renderable list (+0x3ac) was lent to the session boundary.");
        if (const auto *list = o.renderableNodes())
            registerRenderables(*list);
    }
    if (gridNode)
        gridNode->visible = true; // 0x2d7aaa setVisible(true)
}

void RetailWorldSessionBoundary::registerRenderables(const std::vector<RetailVisibilityEntry> &list) {
    for (std::size_t i = 0; i < list.size(); ++i)
        registerRenderable(list[i], i, list.size());
}

void RetailWorldSessionBoundary::clearRenderableList() {
    if (!gridNode)
        throw std::logic_error("GS3DStuff::load 0x2dfe0a toggleCullBatch / 0x2dfe18 renderable clear before "
                               "compileBatch 0x2d94c5.");
    if (renderableCleared)
        throw std::logic_error("GS3DStuff::load step 4's renderable clear ran twice.");
    cullBatch = !cullBatch; // toggleCullBatch 0x2d6dc9: +0x3e9 ^= 1
    renderableCleared = true; // getRenderableNodeList 0x2d6de9 ->used (+8) = 0
}

RetailSceneRenderNode &RetailWorldSessionBoundary::skyBoxRenderNode() { return *skyRender; }

std::uint32_t RetailWorldSessionBoundary::registerNode(RenderNode kind, std::uint32_t identity,
                                                       RetailSceneRenderNode &node, RetailBatchMaterial *material,
                                                       void *data, std::int32_t pass) {
    // The node's SceneManager (+0x118) vt+0xbc: CCustomSceneManager::registerNodeForRendering 0x2d7b99 (not compiling:
    // CSceneManager::registerNodeForRendering 0x2196fd).
    const auto accepted = scene.registerNodeForRendering(node, material, data, pass);
    if (registering) {
        Registration record;
        record.node = kind;
        record.identity = identity;
        record.pass = pass;
        record.data = reinterpret_cast<std::uintptr_t>(data);
        if (material)
            record.material = *material;
        record.accepted = accepted;
        registered.push_back(std::move(record));
    }
    return accepted;
}

void RetailWorldSessionBoundary::skyBoxOnRegisterSceneNode(std::uint32_t identity) {
    // CustomSkyBoxSceneNode::OnRegisterSceneNode 0x2f8495: +0x12c (nothing hides the step-7 sky box) ->
    // registerNodeForRendering(this, NULL, NULL, ESNRP_SKY_BOX) (vt+0xbc, 0x2f84ba); then ISceneNode::
    // OnRegisterSceneNode 0x272871 (`bx lr`).
    if (!sky)
        throw std::logic_error("CustomSkyBoxSceneNode::OnRegisterSceneNode 0x2f8495 before load step 7's sky box.");
    registerNode(RenderNode::skyBox, identity, *skyRender, nullptr, nullptr, 2);
}

RetailSceneRenderNode &RetailWorldSessionBoundary::sunGlowRenderNode() { return *glowRender; }

std::vector<RetailVideoDriverVertexDraw> RetailWorldSessionBoundary::takeVertexDraws() {
    std::vector<RetailVideoDriverVertexDraw> out;
    out.swap(o.driver.vertexDraws);
    return out;
}

std::vector<RetailVideoDriverMeshDraw> RetailWorldSessionBoundary::takeMeshDraws() {
    std::vector<RetailVideoDriverMeshDraw> out;
    out.swap(o.driver.meshDraws);
    return out;
}

std::vector<RetailVideoDriverCall> RetailWorldSessionBoundary::takeDriverCalls() {
    std::vector<RetailVideoDriverCall> out;
    out.swap(o.driver.callOrder);
    return out;
}

void RetailWorldSessionBoundary::sunGlowOnRegisterSceneNode(std::uint32_t identity, std::size_t i) {
    // irr::scene::CBillboardSceneNode::OnRegisterSceneNode 0x2521f1 (the renderable entry is s_sunGlow + 4, so its
    // vt+0x10 is the thunk 0x2521dc, which calls 0x2521f1 on the node).
    if (!glowOwner || !glow.glow)
        throw std::logic_error("CBillboardSceneNode::OnRegisterSceneNode 0x2521f1 on a sun glow renderable entry "
                               "before load step 8's createSunGlow.");
    // 0x2521f2..0x2521fe: +0x130 (the +4 ISceneNode's +0x12c, IsVisible) clear: ISceneNode::OnRegisterSceneNode
    // 0x272871 (`bx lr`) alone.
    if (!glowOwner->visible)
        return;
    // 0x25220c..0x252228: SceneManager (+0x11c: the ISceneNode's +0x118) vt+0xbc registerNodeForRendering(this + 4,
    // this + 0x16c (the ISceneNode-relative +0x168 SMaterial), 1, ESNRP_AUTOMATIC); then ISceneNode::OnRegisterSceneNode
    // (0x252202). Pass 3 (0x2197d0): isCulled (EAC_BOX: the transformed box against the camera's ViewArea box), then
    // getMaterialRenderer(type 13, EMT_TRANSPARENT_ADD_COLOR: transparent) gives an STransparentNodeEntry.
    glowMaterial = retailBillboardMaterialWords(glowOwner->billboard.material(),
                                                textureIdentities("the sun glow billboard's SMaterial"));
    try {
        registerNode(RenderNode::sunGlow, identity, *glowRender, &*glowMaterial,
                     reinterpret_cast<void *>(static_cast<std::uintptr_t>(1)), 3);
    } catch (const std::exception &error) {
        throw std::logic_error(std::string(error.what()) + " [CBillboardSceneNode::OnRegisterSceneNode 0x2521f1 on the "
                                                           "sun glow billboard, renderable entry " +
                               std::to_string(i) + "]");
    }
}

RetailSceneRenderNode &RetailWorldSessionBoundary::trailRenderNode(std::size_t i) {
    if (i >= trailRenders.size())
        throw std::logic_error("Trail mesh node " + std::to_string(i) + " before Trail::CreateMeshSceneNode made it.");
    return *trailRenders[i];
}

void RetailWorldSessionBoundary::trailOnRegisterSceneNode(std::size_t index, std::uint32_t identity) {
    // irr::scene::CMeshSceneNode::OnRegisterSceneNode 0x259c31: +0x12c (IsVisible: the Trail's own setVisible) clear
    // returns (0x259c3c..0x259c46). ReadOnlyMaterials is the ctor's 0, so the Materials array (+0x148: the one trail
    // material) is counted: a transparent renderer counts one transparent material, any other one solid. A solid count
    // registers (this, NULL, NULL, ESNRP_SOLID), a transparent one (this, NULL, NULL, ESNRP_TRANSPARENT). It calls no
    // isCulled itself. ISceneNode::OnRegisterSceneNode 0x272871 is `bx lr`.
    if (!trails.at(index).trail->visible())
        return;
    auto &node = *trailRenders.at(index);
    const bool transparent = node.transparent("irr::scene::CMeshSceneNode::OnRegisterSceneNode 0x259c31");
    registerNode(RenderNode::trail, identity, node, nullptr, nullptr,
                 static_cast<std::int32_t>(transparent ? RetailSceneRenderPass::transparent
                                                       : RetailSceneRenderPass::solid));
}

RetailSceneRenderNode &RetailWorldSessionBoundary::cityLightRenderNode(std::size_t i) {
    if (i >= lightRenders.size())
        throw std::logic_error("collada::CLightSceneNode " + std::to_string(i) + " before load step 4 listed it "
                               "(buildCityRoot).");
    return *lightRenders[i];
}

void RetailWorldSessionBoundary::cityLightOnRegisterSceneNode(std::size_t light, std::uint32_t identity, std::size_t i,
                                                              std::size_t count) {
    // collada::CLightSceneNode (vtable 0x49c0b0, address point +0x1c) vt+0x10: irr::scene::CLightSceneNode::
    // OnRegisterSceneNode 0x259335 (retailLightOnRegisterSceneNode): doLightRecalc 0x259150 over the node's +0x24 and
    // LightData (OG-396: collada::CLightSceneNode ctor 0x2a00f1's, from the light's SLight row: RetailCityScene::
    // lightState), then, +0x12c set, registerNodeForRendering(this, NULL, NULL, ESNRP_LIGHT) on the node's SceneManager
    // (+0x118: CCustomSceneManager::registerNodeForRendering 0x2d7b99, not compiling: 0x2196fd; pass 1 0x21978c).
    const std::string where = "load step 4's city light " + std::to_string(light) + " (renderable entry " +
                              std::to_string(i) + " of " + std::to_string(count) + ")";
    if (!city)
        throw std::logic_error("irr::scene::CLightSceneNode::OnRegisterSceneNode 0x259335 on " + where +
                               " without the session's city scene.");
    const auto state = city->lightNode(light);
    if (!state.absolute)
        throw std::logic_error("irr::scene::CLightSceneNode::doLightRecalc 0x259150 (0x259170 getAbsoluteTransformation) "
                               "on " + where + ": its +0x24 is not definitely known.");
    auto &render = cityLightRenderNode(light);
    // The absolute matrix's definitelyIdentity byte (copied into LightData's matrix, +0x194 + 0x40) is not modelled for
    // a city node (RetailCityScene::NodeState): unknown. Nothing on this path reads the copy.
    std::uint32_t accepted = 0;
    try {
        accepted = retailLightOnRegisterSceneNode(city->lightState(light), *state.absolute, std::nullopt, state.visible,
                                                  scene, render);
    } catch (const std::exception &error) {
        throw std::logic_error(std::string(error.what()) + " [CLightSceneNode::OnRegisterSceneNode 0x259335 on " +
                               where + "]");
    }
    if (registering && state.visible) {
        Registration record;
        record.node = RenderNode::cityLight;
        record.identity = identity;
        record.pass = 1;
        record.accepted = accepted;
        registered.push_back(std::move(record));
    }
}

// OG-390: the session's scene manager as an actor node's SceneManager (+0x118).
struct RetailWorldSessionBoundary::ActorRegistrationHost final : RetailActorRegistrationHost {
    RetailWorldSessionBoundary &b;
    std::uint32_t identity;
    std::shared_ptr<RetailActorDeformationPipeline> pipeline; // held for the call (the scene keeps a weak association)
    ActorRegistrationHost(RetailWorldSessionBoundary &boundary, std::uint32_t id) : b(boundary), identity(id) {}
    bool hasVideoDriver() override { return true; } // getVideoDriver (vt+0x1c): the application's driver
    bool isCulled(RetailActorSceneNode &node) override {
        return b.scene.isCulled(b.actorRender(node));
    }
    const RetailMaterialRendererRegistry &materialRenderers() override {
        if (!b.scene.materialRenderers())
            throw std::logic_error("CColladaMeshSceneNode::onMaterialChanged 0x2a2dd9: the session's video driver has "
                                   "no material renderer registry (getMaterialRenderer vt+0x154).");
        return *b.scene.materialRenderers();
    }
    std::uint32_t registerNodeForRendering(RetailActorSceneNode &node, const RetailActorMaterial &material,
                                           std::size_t data, std::int32_t pass, std::uint32_t) override {
        // vt+0xbc: CCustomSceneManager::registerNodeForRendering 0x2d7b99 (not compiling: 0x2196fd).
        auto *raw = reinterpret_cast<void *>(data);
        const auto accepted = b.scene.registerNodeForRendering(b.actorRender(node), material, raw, pass);
        if (b.registering) {
            Registration record;
            record.node = RenderNode::actor;
            record.identity = identity;
            record.pass = pass;
            record.data = data;
            record.accepted = accepted;
            record.actor = &node;
            record.actorMaterial = &material;
            b.registered.push_back(std::move(record));
        }
        return accepted;
    }
    const RetailActorDeformationPipeline &deformation(RetailActorSceneNode &node) override {
        // The skin mesh's onPrepareBufferForRendering (vt+0x2c, 0x2a2ad6): the node's scene's live composition.
        // OG-402: the scene is the nearest root above the node (rootScene() is set on root nodes only).
        pipeline = retailActorNodeDeformation(node);
        if (!pipeline)
            throw std::logic_error("irr::collada::CSkinnedMeshSceneNode's mesh onPrepareBufferForRendering (vt+0x2c, "
                                   "CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2ad6) on actor skin node '" +
                                   node.uid() + "': its scene has no active RetailActorDeformationPipeline.");
        return *pipeline;
    }
};

RetailSceneRenderNode &RetailWorldSessionBoundary::actorRender(RetailActorSceneNode &node) {
    auto &found = actorRenders[&node];
    if (!found)
        found = std::make_unique<RetailActorSceneRenderNode>(node, actorDriver.get());
    return *found;
}

// OG-390 review: an actor node's RetailActorSceneRenderNode holds nothing but the node pointer it is keyed by, so it
// stands for that pointer exactly as the original's SDefaultNodeEntry / STransparentNodeEntry node word does. It is
// needed only while one of the scene manager's lists names it (a stopped drawAll keeps its entries until one
// completes, SCENE_MANAGER.md "Stale entries"); every other one is dropped before a registration walk, so a node
// destroyed since then leaves no entry behind for a later node at its address.
void RetailWorldSessionBoundary::pruneActorRenders() {
    std::set<const RetailSceneRenderNode *> listed;
    for (const auto &entry : scene.cameraList())
        listed.insert(entry.node);
    for (const auto &entry : scene.skyBoxList())
        listed.insert(entry.node);
    for (const auto &entry : scene.shadowList())
        listed.insert(entry.node);
    for (const auto &entry : scene.solidList())
        listed.insert(entry.node);
    for (const auto &entry : scene.transparentList())
        listed.insert(entry.node);
    for (auto it = actorRenders.begin(); it != actorRenders.end();)
        it = listed.count(it->second.get()) ? std::next(it) : actorRenders.erase(it);
}

RetailSceneRenderNode *RetailWorldSessionBoundary::actorRenderNode(const RetailActorSceneNode &node) const {
    const auto found = actorRenders.find(&node);
    return found == actorRenders.end() ? nullptr : found->second.get();
}

void RetailWorldSessionBoundary::actorOnRegisterSceneNode(RetailActorSceneNode &node, std::uint32_t identity) {
    ActorRegistrationHost host(*this, identity);
    retailActorOnRegisterSceneNode(node, host);
}

// OG-399: a city graph CColladaMeshSceneNode as the scene manager's node (its SDefaultNodeEntry / STransparentNodeEntry
// node word). Its words:
//   +0x120 getAutomaticCulling 0x272a39: the node's (CityMeshNode::automaticCulling; 0 only inside 0x2a2a09's loop);
//   vt+0x34 getTransformedBoundingBox: ISceneNode 0x272b05 (not overridden): while +0x128 has 0x200 (every
//     updateAbsolutePosition recompute sets it) transformBoxEx(+0x24, getBoundingBox()) into the +0xd4 cache, 0x200
//     cleared. getBoundingBox 0x2a2685 is the mesh's vt+0xc (the SMesh +20 box, CityMesh::rawBoundsCm), which never
//     changes, and +0x24 changes only at a recompute, so the cache is that transform of the stored +0x24
//     (RetailCityScene::exportedNode's, when definitely known);
//   vt+0x38 words 12..14 of the same +0x24; vt+0xe8 getCameraOffset (+0x140) and vt+0xf0 getRenderingLayer (+0x144): the
//     ISceneNode ctor's 0.0 (0x27436c) and 0 (0x274372: r6 = 0), which nothing sets on a city node;
//   getRenderVertexCount 0x2a26cd (SDefaultNodeEntry::operator< 0x29f205): getMeshBuffer(data - 1) (mesh vt+4), its
//     vt+0x24 CColladaMeshBuffer::getVertexCount 0x2a1679, the shared source stream's vertex count: the mesh's
//     position count, as the compile's solid sort reads it (retailBatchCityStream);
//   vt+0x1c render: CColladaMeshSceneNode::render 0x2a2f5d. Its database-path filter (0x2a2f6e..0x2a2fda: strstr against
//     the strings getType 0x2a27b1 answers 'emty' for) returns before any driver call; any other node's draw
//     (getVideoDriver, setTransform(WORLD, +0x24), setMaterial(CMaterial::get(+0x160[data - 1])), drawMeshBuffer) is
//     recorded on the application driver (OG-397: retailColladaMeshRender, RetailVideoDriverMeshDraw).
struct RetailWorldSessionBoundary::CityMeshRenderNode final : RetailSceneRenderNode {
    RetailWorldSessionBoundary &b;
    CityMeshNode &mesh;
    CityMeshRenderNode(RetailWorldSessionBoundary &boundary, CityMeshNode &node) : b(boundary), mesh(node) {}
    std::string where() const { return "city mesh node " + std::to_string(mesh.node); }
    RetailSceneMatrix absolute(const char *caller) const {
        const auto state = b.city ? b.city->exportedNode(mesh.node) : RetailCityScene::NodeState{};
        if (!b.city || !state.absolute)
            throw std::logic_error(std::string(caller) + " on " + where() +
                                   ": its +0x24 (AbsoluteTransformation) is not definitely known.");
        return *state.absolute;
    }
    std::int32_t automaticCulling() override { return mesh.automaticCulling; }
    RetailBatchBox transformedBoundingBox() override {
        if (!mesh.mesh->rawBoundsCm)
            throw std::logic_error("CColladaMeshSceneNode::getBoundingBox 0x2a2685 on " + where() +
                                   ": its mesh has no serialized SMesh box.");
        const auto box = retailSceneTransformBoxEx(absolute("ISceneNode::getTransformedBoundingBox 0x272b05"),
                                                   *mesh.mesh->rawBoundsCm);
        RetailBatchBox out;
        out.minimum = box[0];
        out.maximum = box[1];
        return out;
    }
    RetailBatchVector absoluteTranslation() override {
        const auto m = absolute("ISceneNode::getAbsoluteTransformation 0x272875");
        return {m[12], m[13], m[14]};
    }
    float cameraOffset() override { return 0.f; }
    std::int32_t renderingLayer() override { return 0; }
    std::int32_t renderVertexCount(void *) override { return static_cast<std::int32_t>(mesh.mesh->positions.size()); }
    // OG-397: CColladaMeshSceneNode::render 0x2a2f5d through retailColladaMeshRender (the one owner, shared with the
    // actor mesh nodes) into the application driver: setTransform(ETS_WORLD, +0x24) into its transforms, then one
    // RetailVideoDriverMeshDraw (the CMaterial's SMaterial image, the mesh buffer).
    struct Render final : RetailColladaMeshRender {
        CityMeshRenderNode &n;
        std::optional<RetailSceneMatrix> world;
        const RetailBatchMaterial *material = nullptr;
        explicit Render(CityMeshRenderNode &node) : n(node) {}
        bool hasMesh() override { return n.mesh.mesh != nullptr; }
        // getType 0x2a27b1's 'emty' answer is the same five strstr matches on the same path (K23's node type).
        bool databasePathFiltered() override {
            if (!n.b.cityVisibility)
                throw std::logic_error("CColladaMeshSceneNode::render 0x2a2f6e on " + n.where() +
                                       " without the session's K23 visibility host (its mesh database path).");
            return n.b.cityVisibility->type(n.mesh.node) == retailVisibilityEmptyType;
        }
        bool hasVideoDriver() override { return true; } // getVideoDriver (vt+0x1c): the application's driver
        void setWorldTransform() override {
            world = n.absolute("CColladaMeshSceneNode::render 0x2a3004 (setTransform(ETS_WORLD, +0x24))");
            n.b.o.driver.transforms.setTransform(RetailVideoDriverTransforms::world, *world);
        }
        bool hasMeshBuffer(std::size_t buffer) override {
            if (buffer >= n.mesh.mesh->buffers.size())
                throw std::logic_error("CColladaMesh::getMeshBuffer 0x2a0e81 (CColladaMeshSceneNode::render 0x2a3014) "
                                       "on " + n.where() + ": mesh buffer " + std::to_string(buffer) +
                                       " is past its array (unchecked in the original).");
            return true; // a CColladaMesh's buffer array holds no NULL
        }
        bool readOnlyMaterials() override { return false; } // +0x154: the ctor's 0 (0x2a2c30); nothing sets it
        void setMaterial(std::size_t buffer, bool bufferMaterial) override {
            if (bufferMaterial)
                throw std::logic_error("CColladaMeshBuffer::getMaterial (CColladaMeshSceneNode::render 0x2a302a) on " +
                                       n.where() + ": ReadOnlyMaterials is not modelled.");
            material = &n.mesh.materials.at(buffer); // 0x2a3054 CMaterial::get(+0x160[buffer])
        }
        void drawMeshBuffer(std::size_t buffer) override {
            RetailVideoDriverMeshDraw draw;
            draw.source = RetailVideoDriverMeshDraw::Source::cityMesh;
            draw.node = n.mesh.node;
            draw.mesh = n.mesh.mesh;
            draw.buffer = buffer;
            draw.world = *world;
            draw.material = material;
            n.b.o.driver.callOrder.push_back(
                {RetailVideoDriverCall::Kind::meshDraw, static_cast<std::uint32_t>(n.b.o.driver.meshDraws.size())});
            n.b.o.driver.meshDraws.push_back(std::move(draw));
        }
    };
    void render(void *data) override {
        Render render(*this);
        retailColladaMeshRender(render, data);
    }
};

// OG-399: the city mesh node and the session's scene manager (its SceneManager, +0x118) as retailColladaMeshOn-
// RegisterSceneNode reads them: IsVisible (+0x12c) is the K23 host's flag (updateVisibility's AddRenderables shows the
// listed billboard subtree nodes), the mesh is the node's binding, the driver is the application's, isCulled is the
// session manager's over CityMeshRenderNode, a plain IColladaMesh's onPrepareBufferForRendering returns 16 (0x2b2e11).
struct RetailWorldSessionBoundary::CityMeshRegistration final : RetailColladaMeshRegistration {
    RetailWorldSessionBoundary &b;
    CityMeshNode &mesh;
    CityMeshRenderNode &render;
    CityMeshRegistration(RetailWorldSessionBoundary &boundary, CityMeshNode &node, CityMeshRenderNode &renderNode)
        : b(boundary), mesh(node), render(renderNode) {}
    bool isVisible() override { return b.cityVisibility->visible(mesh.node); }
    bool hasMesh() override { return mesh.mesh != nullptr; }
    RetailActorMaterialPasses &materialPasses() override { return mesh.passes; }
    std::size_t materialCount() override { return mesh.materials.size(); }
    std::uint32_t materialType(std::size_t i) override { return mesh.materials.at(i).type; }
    bool hasVideoDriver() override { return true; } // getVideoDriver (vt+0x1c): the application's driver
    const RetailMaterialRendererRegistry &materialRenderers() override {
        if (!b.scene.materialRenderers())
            throw std::logic_error("CColladaMeshSceneNode::onMaterialChanged 0x2a2dd9: the session's video driver has "
                                   "no material renderer registry (getMaterialRenderer vt+0x154).");
        return *b.scene.materialRenderers();
    }
    bool isCulled() override { return b.scene.isCulled(render); }
    std::size_t meshBufferCount() override { return mesh.mesh->buffers.size(); }
    void setMeshBufferByte9(std::size_t buffer, std::uint8_t value) override {
        auto &bytes = b.cityByte9[mesh.mesh];
        bytes.resize(mesh.mesh->buffers.size());
        bytes.at(buffer) = value;
    }
    std::optional<std::int32_t> automaticCulling() override { return mesh.automaticCulling; }
    void setAutomaticCulling(std::int32_t value) override { mesh.automaticCulling = value; }
    std::uint32_t prepareBuffer(std::size_t) override { return 16; } // IColladaMesh 0x2b2e11
    std::uint32_t registerBuffer(std::size_t buffer, std::int32_t pass, std::uint32_t) override {
        auto &material = mesh.materials.at(buffer);
        auto *data = reinterpret_cast<void *>(buffer + 1);
        const auto accepted = b.registerNode(RenderNode::cityMesh, mesh.node, render, &material, data, pass);
        if (b.registering)
            b.registered.back().cityMaterial = &material;
        return accepted;
    }
};

void RetailWorldSessionBoundary::cityMeshOnRegisterSceneNode(std::uint32_t node, std::size_t i, std::size_t count) {
    const std::string where = "city mesh node " + std::to_string(node) + " (renderable entry " + std::to_string(i) +
                              " of " + std::to_string(count) + ")";
    const auto *nodes = o.visibilityNodes ? o.visibilityNodes() : nullptr;
    if (!city || !cityVisibility || !nodes)
        throw std::logic_error("irr::scene::CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 on " + where +
                               " without the session's city scene and its K23 visibility host.");
    auto &record = cityMeshes[node];
    if (!record) {
        const auto &world = nodes->cityWorld();
        const auto &binding = world.meshBindings.at(node);
        if (!binding.mesh || !binding.scene || !binding.geometry)
            throw std::logic_error("irr::scene::CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 on " + where +
                                   ": the city graph binds no mesh to it.");
        auto made = std::make_unique<CityMeshNode>();
        made->node = node;
        made->mesh = binding.mesh;
        auto &identities = textureIdentities(where);
        const auto texture = [&](const std::string &name) { return identities.texture(name); };
        for (std::size_t b = 0; b < binding.mesh->buffers.size(); ++b)
            made->materials.push_back(retailCityMeshMaterialWords(
                resolveCityMaterial(*o.city, *binding.scene, *binding.scene, *binding.geometry, *binding.mesh, b),
                texture));
        record = std::move(made);
    }
    auto &render = cityMeshRenders[node];
    if (!render)
        render = std::make_unique<CityMeshRenderNode>(*this, *record);
    CityMeshRegistration registration(*this, *record, *render);
    try {
        retailColladaMeshOnRegisterSceneNode(registration);
    } catch (const std::exception &error) {
        throw std::logic_error(std::string(error.what()) + " [CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 on " +
                               where + "]");
    }
}

RetailTextureIdentities &RetailWorldSessionBoundary::textureIdentities(const std::string &what) {
    if (!textures.bound()) {
        const auto *nodes = o.visibilityNodes ? o.visibilityNodes() : nullptr;
        if (!nodes)
            throw std::logic_error("A texture identity (SMaterial texture word) for " + what +
                                   " before load step 4's compile stream (the identities' first block) exists.");
        textures.bindCompileStream(nodes->cityStream());
    }
    return textures;
}

RetailBatchMaterial RetailWorldSessionBoundary::actorMaterialWords(const RetailActorMaterial &material) {
    auto &identities = textureIdentities("the actor CMaterial '" + material.uid() +
                                         "' (SMaterial::operator< 0x29ef81, CCustomSceneManager::drawAll 0x2d87a9)");
    // A resource built in memory (no load reported its image table) is numbered here, its whole table in record order.
    identities.numberImageTable(material.sourceResource());
    try {
        return retailActorMaterialWords(
            material, [&](const std::string &name) { return identities.texture(name); },
            [&](const void *word) { return identities.storedTexture(word); });
    } catch (const std::exception &error) {
        throw std::logic_error(std::string(error.what()) + " [the actor CMaterial '" + material.uid() + "']");
    }
}

const RetailWorldSessionBoundary::CityMeshNode *RetailWorldSessionBoundary::cityMeshNode(std::uint32_t node) const {
    const auto found = cityMeshes.find(node);
    return found == cityMeshes.end() ? nullptr : found->second.get();
}

RetailSceneRenderNode *RetailWorldSessionBoundary::cityMeshRenderNode(std::uint32_t node) const {
    const auto found = cityMeshRenders.find(node);
    return found == cityMeshRenders.end() ? nullptr : found->second.get();
}

std::vector<std::optional<std::uint8_t>> RetailWorldSessionBoundary::cityMeshBufferByte9(const CityMesh &mesh) const {
    const auto found = cityByte9.find(&mesh);
    return found == cityByte9.end() ? std::vector<std::optional<std::uint8_t>>{} : found->second;
}

void RetailWorldSessionBoundary::registerRenderable(const RetailVisibilityEntry &entry, std::size_t i,
                                                    std::size_t count) {
    // CCustomSceneManager::OnRegisterSceneNode 0x2d7a84..0x2d7a8a: list[i]->vt+0x10.
    if (!entry)
        throw std::logic_error("CCustomSceneManager::OnRegisterSceneNode 0x2d7a8a through renderable entry " +
                               std::to_string(i) + ", a NULL node (updateVisibility pushes s_sunGlow ? s_sunGlow + 4 "
                               ": NULL): the original calls through it.");
    const auto id = *entry;
    // updateVisibility pushes GS3DStuff::lightsNodes last (after the impacts; RetailVisibilityPass::update), as-is:
    // the last lightCount() entries are the step-4 lights (their identities are RetailVisibilityWorld::lights', not
    // graph indices).
    const std::size_t lights = city ? city->lightCount() : 0;
    if (i + lights >= count) {
        cityLightOnRegisterSceneNode(i + lights - count, id, i, count);
        return;
    }
    const auto *nodes = o.visibilityNodes ? o.visibilityNodes() : nullptr;
    if (!nodes)
        throw std::logic_error("CCustomSceneManager::OnRegisterSceneNode 0x2d7a59: no K23 visibility host resolves "
                               "the renderable entries' identities.");
    using NodeClass = RetailWorldVisibilityHost::NodeClass;
    switch (nodes->nodeClass(id)) {
    case NodeClass::city: {
        const auto type = nodes->type(id);
        // collada::CRootSceneNode::OnRegisterSceneNode 0x29c495 (also CustomBillboardSceneNode's, vtable 0x4aa228):
        // +0x1d8 is 1 on every city root (the ctor's, 0x29d1ba; nothing clears it), so it runs ISceneNode::
        // OnRegisterSceneNode 0x272871 (`bx lr`) alone. collada::CSceneNode (vtable 0x4a06a8) and CEmptySceneNode
        // (vtable 0x48aa80, vt+0x10 at 0x48aaac) keep 0x272871.
        // OG-399: a CColladaMeshSceneNode whose getType 0x2a27b1 answers 'emty' (its mesh's database path matches the
        // render() filter) keeps its class's vt+0x10, 0x2a2a09: the class, not the type, selects the function.
        const bool meshNode = (type == retailVisibilityMeshType || type == retailVisibilityEmptyType) &&
                              nodes->cityWorld().meshBindings.at(id).mesh;
        if (meshNode) {
            // CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 (retailColladaMeshOnRegisterSceneNode).
            cityMeshOnRegisterSceneNode(id, i, count);
            return;
        }
        if (type == retailVisibilityRootType || type == retailVisibilityBillboardType ||
            type == retailVisibilityContainerType || type == retailVisibilityEmptyType)
            return;
        if (type == retailVisibilityMeshType)
            throw std::logic_error("irr::scene::CColladaMeshSceneNode::OnRegisterSceneNode 0x2a2a09 on city mesh "
                                   "node " + std::to_string(id) + " (renderable entry " + std::to_string(i) +
                                   "): the city graph binds no mesh to it.");
        if (type == retailVisibilitySkinType)
            throw std::logic_error("collada::CSkinnedMeshSceneNode OnRegisterSceneNode (vt+0x10) on city node " +
                                   std::to_string(id) + ": no skinned city mesh is reconstructed.");
        if (type == retailVisibilityLodType)
            throw std::logic_error("LODSceneNode::OnRegisterSceneNode 0x2d2e95 on city node " + std::to_string(id) +
                                   ": no LOD node stays in the retail city (AddXRef drops them).");
        if (type == retailVisibilityLightType)
            throw std::logic_error("irr::scene::CLightSceneNode::OnRegisterSceneNode 0x259335 on city light node " +
                                   std::to_string(id) + " below a billboard root: no native light owner.");
        throw std::logic_error("OnRegisterSceneNode (vt+0x10) of a city node of unknown class (getType " +
                               std::to_string(type) + ").");
    }
    case NodeClass::bulletManager:
        bulletManagerOnRegisterSceneNode(); // BulletTraceManager::OnRegisterSceneNode 0x2f035d
        return;
    case NodeClass::skyBox:
        skyBoxOnRegisterSceneNode(id);
        return;
    case NodeClass::sunGlow:
        sunGlowOnRegisterSceneNode(id, i);
        return;
    case NodeClass::trail: {
        // OG-651: the entry names one of this boundary's trail meshes (Trail +0x48's CMeshSceneNode).
        const auto *trail = nodes->trailNode(id);
        for (std::size_t t = 0; t < trails.size(); ++t)
            if (&trails[t] == trail) {
                trailOnRegisterSceneNode(t, id);
                return;
            }
        throw std::logic_error("irr::scene::CMeshSceneNode::OnRegisterSceneNode 0x259c31 on a trail renderable entry "
                               "that names none of the session's Trail mesh nodes.");
    }
    case NodeClass::actor: {
        // OG-390: the entry's own vt+0x10 by its class (retailActorOnRegisterSceneNode), registering onto this
        // session's scene manager. A stop inside it names the entry.
        // OG-765: the list is GS3DStuff::updateVisibility's, and only a frame of GS3DStuff::update makes it anew. While
        // another state is on top (the pause menu's 350 ms fade, a tutorial) the world is still drawn, and the HUD, which
        // is updated before the states, can destroy a scene that is in the list: a released weapon button tells a police
        // officer that they are aimed at, and NPC::equipWeapon destroys the old Weapon (0x315f04). The original calls
        // vt+0x10 of the freed node (0x2d7a84..0x2d7a8a).
        if (nodes->actorDestroyed(id)) {
            retailReportDeviation("CCustomSceneManager::OnRegisterSceneNode 0x2d7a8a",
                                  "a scene node in the list was destroyed after the list was made; the original calls a "
                                  "function of the freed node, the port leaves it out of the picture");
            return;
        }
        auto *actor = nodes->actorNode(id);
        try {
            actorOnRegisterSceneNode(*actor, id);
        } catch (const std::exception &error) {
            std::string tag;
            for (int k = 0; k < 4; ++k)
                tag += static_cast<char>((actor->type() >> (8 * k)) & 0xffu);
            throw std::logic_error(std::string(error.what()) + " [OnRegisterSceneNode (vt+0x10, CCustomSceneManager::"
                                   "OnRegisterSceneNode 0x2d7a8a) of actor scene node '" + tag + "' " + actor->uid() +
                                   ", renderable entry " + std::to_string(i) + " of " + std::to_string(count) + "]");
        }
        return;
    }
    }
    throw std::logic_error("Unknown RetailWorldVisibilityHost node class.");
}

void RetailWorldSessionBoundary::attachBatchGrid(RetailBatchGrid &grid) {
    if (!batchRoot)
        throw std::logic_error("CCustomSceneManager::compileBatch 0x2d94c5 before load step 4's setBatchRoot.");
    if (gridNode)
        throw std::logic_error("CCustomSceneManager::compileBatch 0x2d94c5 ran twice (+0x3d8 set: the session "
                               "compiles once).");
    BatchGridNode node;
    node.grid = &grid;
    // The ISceneNode ctor's updateAbsolutePosition (no parent): the recomposed relative; the root's addChild leaves it.
    node.absolute = retailRootChildRelative({0.f, 0.f, 0.f});
    gridNode = node;
    try {
        addRootChild(RetailSessionRootChild::batchGrid, 0); // 0x2d957e root addChild (vt+0x6c)
    } catch (...) {
        gridNode.reset();
        throw;
    }
    gridNode->visible = true;         // 0x2d958c setVisible(+0x3e8 byte: the ctor's 1, 0x2d7374)
    gridNode->automaticCulling = 2;   // 0x2d9592 setAutomaticCulling(EAC_FRUSTUM_BOX)
}

RetailSceneRenderNode &RetailWorldSessionBoundary::batchGridRenderNode() { return *gridRender; }

std::vector<RetailVideoDriverBatchDraw> RetailWorldSessionBoundary::takeBatchDraws() {
    std::vector<RetailVideoDriverBatchDraw> out;
    out.swap(o.driver.batchDraws);
    return out;
}

void RetailWorldSessionBoundary::batchGridOnRegisterSceneNode() {
    if (!gridNode)
        throw std::logic_error("CBatchGridSceneNode::OnRegisterSceneNode 0x2da2e1 before compileBatch 0x2d94c5.");
    gridNode->grid->onRegisterSceneNode(*gridRender);
}

void RetailWorldSessionBoundary::driverSetOption(std::uint32_t option, bool value, const char *caller) {
    // CCommonGLDriver::setOption 0x2c5a51: CNullDriver::setOption 0x2bf775 on the option word (the owners'), then for
    // (option & 0x80) && !value the flush (vt+0x1d8, 0x2c5a76) and the compile-list test (+0x544, 0x2c5a7a): NULL
    // outside compileBatch (endCompile 0x2c53a4 clears it), so 0x80 is not set again.
    if (!o.setDriverOption)
        throw std::logic_error(std::string("CCommonGLDriver::setOption 0x2c5a51 (") + caller +
                               "): no application option word (RetailVideoDriverOptions) was lent to the session "
                               "boundary.");
    o.setDriverOption(option, value);
    if ((option & 0x80u) && !value)
        o.driver.dynamicBatch.flush();
}

void RetailVideoDriverDynamicBatch::flush() {
    // CCommonGLDriver::flush 0x2c5fa1 outside a compile.
    ++flushes;
    if (heldIndices == 0) // 0x2c5fba +0x4d8 vt+0x3c: nothing batched
        return;
    throw std::logic_error("CCommonGLDriver::flush 0x2c5fa1 over a dynamic CBatchBuffer (+0x4d8) holding " +
                           std::to_string(heldIndices) +
                           " indices: its drawMeshBuffer (0x2c606c) has no native consumer.");
}

RetailActorScene &RetailWorldSessionBoundary::impact(std::size_t i) {
    if (i >= impacts.size())
        throw std::out_of_range("BulletTraceManager impact " + std::to_string(i) + " before or beyond the ctor's 8.");
    return *impacts[i];
}

// GS3DStuff::load step 4: city->getSceneNodeFromUID("sun_dummy-node") (a depth-first search below
// the city node, whose children are the parts in loadCityPart order), then getPosition (vt+0xb0): the
// SNode's translation. The original dereferences a NULL result in the sky ctor.
RetailBillboardPoint RetailWorldSessionBoundary::sunPosition() {
    if (!sun) {
        if (!o.city)
            throw std::logic_error("GS3DStuff sunNode before step 3's city parts (GS3DStuff::city is NULL).");
        for (const auto &part : o.city->districts) {
            const auto &nodes = part.scene.nodes;
            std::vector<std::vector<std::size_t>> children(nodes.size());
            std::vector<std::size_t> roots;
            for (std::size_t i = 0; i < nodes.size(); ++i) {
                const auto parent = nodes[i].parent;
                if (parent < 0)
                    roots.push_back(i);
                else if (static_cast<std::size_t>(parent) < nodes.size())
                    children[static_cast<std::size_t>(parent)].push_back(i);
                else
                    throw std::runtime_error("City part " + part.scene.path + " has a node with an invalid parent.");
            }
            std::vector<std::size_t> stack(roots.rbegin(), roots.rend());
            while (!stack.empty() && !sun) {
                const auto i = stack.back();
                stack.pop_back();
                if (nodes[i].name == retailSunNodeUid) {
                    sun = &nodes[i];
                    break;
                }
                for (auto it = children[i].rbegin(); it != children[i].rend(); ++it)
                    stack.push_back(*it);
            }
            if (sun)
                break;
        }
        if (!sun)
            throw std::runtime_error("GS3DStuff::load step 4: no city node has the UID sun_dummy-node (the original "
                                     "dereferences the NULL sun node).");
    }
    return sun->translation;
}

void RetailWorldSessionBoundary::attachSkyBox(RetailSkyBox &box) {
    if (sky)
        throw std::logic_error("GS3DStuff::load step 7 attached a second sky box.");
    // root addChild (vt+0x6c), setRotation(quaternion::set(-pi/2, 0, 0)), drop: the root keeps it.
    addRootChild(RetailSessionRootChild::skyBox, 0);
    sky = SkyBoxNode{&box, retailSkyBoxRelative()};
    skyOwner = &box;
}

void RetailWorldSessionBoundary::addSunGlowBillboard() {
    if (glow.created)
        throw std::logic_error("GS3DStuff::load step 8 created a second sun glow billboard.");
    sunGlowChild = &addRootChild(RetailSessionRootChild::sunGlowBillboard, 0); // addBillboardSceneNode(NULL, ...)
    glow.created = true; // parent NULL is the root
}

void RetailWorldSessionBoundary::attachSunGlow(RetailSunGlow &value) {
    if (!glow.created || glow.cameraChild)
        throw std::logic_error("Sun glow statements without step 8's addBillboardSceneNode.");
    glow.glow = &value;
    glowOwner = &value;
    // The active camera's addChild (0x2e019e): child->remove() takes it out of the root's Children list; it is
    // the camera's child (RetailCameraManager's node holds no Children list: SunGlowNode::cameraChild).
    o.graph.removeRootChild(*sunGlowChild);
    glow.cameraChild = true;
}

std::int32_t RetailWorldSessionBoundary::playerContext() {
    if (!o.playerTest)
        throw std::logic_error("PlayerTest::GetPlayer() +428 before step 9 (PlayerTest::s_player is NULL).");
    return o.playerContext;
}

void RetailWorldSessionBoundary::createTrailMesh(const RetailTrail &trail) {
    for (const auto &node : trails)
        if (node.trail == &trail)
            throw std::logic_error("Trail::CreateMeshSceneNode ran twice for one Trail.");
    // The texture is fetched after the node's material statements (0x348e8e); getTexture has no
    // effect on the node, so the order is unobservable here.
    const auto trailTexture = o.driver.textures.getTexture(retailTrailTexturePath);
    trails.push_back(retailTrailCreateMeshSceneNode(trail, trailTexture));
    try {
        trailRenders.push_back(std::make_unique<TrailRenderNode>(*this, trails.size() - 1)); // OG-651
        addRootChild(RetailSessionRootChild::trailMesh, trails.size() - 1); // addMeshSceneNode(mesh, NULL, ...)
    } catch (...) {
        trails.pop_back();
        trailRenders.resize(trails.size());
        throw;
    }
}

void RetailWorldSessionBoundary::applyFog(const RetailSessionFog &fog) {
    o.driver.fog.setFog(fog.color, fog.fogType != 0, fog.start, fog.end, fog.density, fog.pixelFog, fog.rangeFog);
}

void RetailWorldSessionBoundary::applyOrientation(std::int32_t orientation3D, std::int32_t ortho) {
    o.driver.orientation.orientation3D = orientation3D; // vt+0x1a4 setOrientation3D: +0x4c0
    o.driver.orientation.ortho = ortho;                 // vt+0x19c setOrthoOrientation: +0x4bc
}

void RetailWorldSessionBoundary::decodePreloadSound(int id) {
    throw std::logic_error("SoundManager::_getSoundData 0x352f4d(" + std::to_string(id) +
                           "): CSoundDataPool / CSoundDecoderMSWAV are not ported (the retail Res.array has no "
                           "0x100000 preload entry, so SoundManager::allocBuffers never reaches it).");
}

void RetailWorldSessionBoundary::createBulletImpacts() {
    if (material || !impacts.empty())
        throw std::logic_error("BulletTraceManager() ran twice (GS3DStuff::s_bulletManager).");
    material = retailBulletTraceMaterial();
    // CColladaDatabase::constructScene(name, true, &DefaultFactory) 0x297e45: one CResFileManager load
    // (NULL for a missing file; the native scene reader throws instead), then per call constructScene()
    // const 0x296dc1 and, with the `true`, constructAnimator() const 0x297c51 added to the scene root
    // (vt+0x7c) and dropped. Emitter / force / light SNodes construct as RetailActorScene nodes (OG-231).
    if (!impactResource)
        impactResource = RetailActorLoadedResource::load(o.files, retailBulletImpactPath);
    for (std::size_t i = 0; i < retailBulletImpactCount; ++i) {
        // OG-431: the construction, the constructScene(true) animator tail (OG-235) and setVisible(false) (vt+0x50)
        // are retailConstructBulletImpact's (shared with CityRender).
        auto scene = retailConstructBulletImpact(impactResource, o.animators);
        o.graph.attachActor(scene); // getRootSceneNode()->addChild (vt+0x6c)
        impacts.push_back(std::move(scene));
    }
}

RetailBulletTraceHost &RetailWorldSessionBoundary::bulletTraceHost() { return *bulletHost; }

RetailBulletTraceSceneNode &RetailWorldSessionBoundary::bulletManagerSceneNode() { return *bulletNode; }

RetailSceneRenderNode &RetailWorldSessionBoundary::bulletManagerRenderNode() { return *bulletNode; }

RetailSceneDrawAllHost &RetailWorldSessionBoundary::sceneDrawAllHost() {
    o.driver.transforms.calls.clear(); // OG-743: one drawAll's calls; the list grew with every frame before
    return *drawAllHost;
}

RetailSceneRenderNode &RetailWorldSessionBoundary::cameraRenderNode() { return *cameraRender; }

RetailBatchVector RetailWorldSessionBoundary::cameraAbsolutePosition(const char *caller) const {
    // ISceneNode::getAbsolutePosition (vt+0xb8): AbsoluteTransformation (+0x24) words 12..14.
    if (!cameraStored)
        throw std::logic_error(std::string(caller) + ": the CameraManager camera's getAbsolutePosition before load step 5 "
                                                     "added it (CameraManager::getInstance 0x2dfee6).");
    const auto &abs = *cameraStored;
    return {abs[12], abs[13], abs[14]};
}

void RetailWorldSessionBoundary::cameraOnRegisterSceneNode() {
    // CCameraSceneNode::OnRegisterSceneNode 0x256fbd. 0x256fce: +0x12c (IsVisible): the CameraManager camera is never
    // hidden (no setVisible on CameraManager +8), so the body runs.
    const char *const self = "CCameraSceneNode::OnRegisterSceneNode 0x256fbd";
    const auto position = cameraAbsolutePosition(self); // 0x256ff8 vt+0xb8
    // The projection (+0x284) is the one the last recalculateProjectionMatrix 0x25696d left (OG-382: cameraProjection(),
    // with the Orientation3DProjectionTransform 0x2bfe71 of that call's orientation); this function does not rebuild it
    // and reads neither the FOV, the aspect, near nor far. load step 5 (addCameraNode) sets it with cameraStored.
    if (!projection)
        throw std::logic_error(std::string(self) + ": the camera's projection (+0x284) before load step 5's "
                                                   "onChangedSceneManager 0x257169.");
    const auto &node = o.camera.node;
    // The lookAt (0x2570c8, buildCameraLookAtMatrixLH into +0x1fc), getVideoDriver()->Orientation3DViewTransform(+0x1fc,
    // getOrientation3D()) (0x2570ca..0x2570f6; +0x4c0, the driver ctor's 0 until setOrientation3D), +0x23c = 0
    // (0x2570e0), setTransformState(ETS_VIEW) (0x257106) and recalculateViewArea 0x256e3d (0x25710a): the ViewArea.
    cameraFrustum = retailCameraOnRegisterSceneNode(position, node.target /* +0x150 */, node.up /* +0x15c */,
                                                    projection->matrix, o.driver.orientation.orientation3D);
    // 0x25710e..0x257142: getActiveCamera (vt+0xac) == this: registerNodeForRendering(this, NULL, NULL, ESNRP_CAMERA)
    // (vt+0xbc). Then ISceneNode::OnRegisterSceneNode 0x272870 (`bx lr`).
    if (scene.activeCamera() == camera.get())
        scene.registerNodeForRendering(*cameraRender, nullptr, nullptr,
                                       static_cast<std::int32_t>(RetailSceneRenderPass::camera));
}

void RetailVideoDriverTransforms::setTransform(std::int32_t state, const RetailSceneMatrix &matrix) {
    // CCommonGLDriver::setTransform 0x2c7688 (vt+0x3c): the matrix copy into the state's slot.
    if (state < 0 || state >= static_cast<std::int32_t>(matrices.size()))
        throw std::logic_error("CCommonGLDriver::setTransform 0x2c7688 state " + std::to_string(state) +
                               ": only ETS_VIEW, ETS_WORLD and ETS_PROJECTION have a native matrix slot.");
    matrices[static_cast<std::size_t>(state)] = matrix;
    calls.push_back(state);
}

RetailBulletTraceManager &RetailWorldSessionBoundary::attachedBulletManager(const char *callee) {
    if (!bullets)
        throw std::logic_error(std::string(callee) + " before GS3DStuff::load step 12's root addChild(BulletTraceManager).");
    return *bullets;
}

void RetailWorldSessionBoundary::bulletManagerOnAnimate() {
    attachedBulletManager("BulletTraceManager::OnAnimate 0x2f064d").onAnimate(); // vt+0x14 (the time is unused)
}

namespace {
// CCustomSceneManager::update 0x2d7179's calls outside the manager on the session's scene graph.
struct SceneUpdateHost final : RetailSceneUpdateHost {
    RetailVirtualTimer &timer;
    std::function<void(std::uint32_t)> root;
    SceneUpdateHost(RetailVirtualTimer &t, std::function<void(std::uint32_t)> r) : timer(t), root(std::move(r)) {}
    std::uint32_t virtualTime() override { return timer.getTime(); } // 0x2d71ba irr::os::Timer::getTime 0x1e088c
    void animateRoot(std::uint32_t time) override { root(time); }    // 0x2d71b4 root vt+0x14
};

} // namespace

void RetailWorldSessionBoundary::updateScene(float timeMs, bool dontAnimate, RetailVirtualTimer &timer) {
    SceneUpdateHost host(timer, [this](std::uint32_t time) { animateSceneRoot(time); });
    scene.update(timeMs, dontAnimate, host);
}

void RetailWorldSessionBoundary::animateSceneRoot(std::uint32_t time) {
    // ISceneNode::OnAnimate 0x273335 on the root (the manager's ISceneNode subobject, secondary vtable 0x4a73a0
    // slot +0x14): its visibility (+0x12c) and option 1, its animators (+0xfc), updateAbsolutePosition(false)
    // (vt+0xd0), every child's OnAnimate (vt+0x14) in Children (+0xf0) order, then flags (+0x128) &= ~0x40.
    // RetailActorGraph's root is that node. OG-366: its Children list is the root's one list: the actor scenes the
    // graph owns (scene-pool actors, the Player, weapons, explosions, impacts) and this boundary's root children
    // (the city node from load step 3, the city lights from step 4, the camera from step 5, the sky box, the sun
    // glow billboard until the camera takes it, trail meshes, the BulletTraceManager), each appended at its
    // original addChild. Each child's own OnAnimate runs in that order; the first unported one throws.
    o.graph.animateRoot(time);
}

void RetailWorldSessionBoundary::bulletManagerOnRegisterSceneNode() {
    attachedBulletManager("BulletTraceManager::OnRegisterSceneNode 0x2f035d").onRegisterSceneNode(*bulletNode); // vt+0x10
}

void RetailWorldSessionBoundary::attachBulletManager(RetailBulletTraceManager &manager) {
    if (bullets)
        throw std::logic_error("GS3DStuff::load step 12 attached a second BulletTraceManager.");
    if (!material)
        throw std::logic_error("BulletTraceManager attached before its ctor's material and impacts.");
    addRootChild(RetailSessionRootChild::bulletManager, 0); // root addChild 0x2e03a0, drop: the root keeps it
    bullets = &manager;
}

std::vector<RetailBulletTraceDraw> RetailWorldSessionBoundary::takeBulletTraceDraws() {
    auto taken = std::move(draws);
    draws.clear();
    return taken;
}
