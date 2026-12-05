#include "world_host_boundary.h"

#include "FileSystemBase.h"
#include "IFileStream.h"
#include "retail_actor_resource.h"
#include "retail_player_object.h"

#include <cstring>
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
    } catch (...) {
        files.closeFile(file);
        throw;
    }
    files.closeFile(file); // file->drop()
    // addTexture 0x2b8279 (the manager keeps the reference; the caller's drop leaves it).
    loaded.push_back(std::make_unique<Texture>(Texture{name, std::move(image)}));
    const auto identity = static_cast<std::uint64_t>(loaded.size());
    byName.emplace(name, identity);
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

RetailBillboardMaterial retailBulletTraceMaterial() {
    RetailBillboardMaterial material; // SMaterial ctor (0x2f101e)
    material.state.setFlag(2, false);
    material.state.setFlag(256, false);
    material.setType(13);
    material.state.setFlag(512, false);
    material.state.setFlag(1024, false);
    return material;
}

void retailWepaonAnimCallback(RetailTimeline &, void *node) {
    if (!node)
        throw std::invalid_argument("WepaonAnimCallback with NULL callbackData (the original calls through it).");
    static_cast<RetailActorSceneNode *>(node)->setVisible(false);
}

// ---------------------------------------------------------------- the bullet trace host
struct RetailWorldSessionBoundary::BulletHost final : RetailBulletTraceHost {
    RetailWorldSessionBoundary &b;
    explicit BulletHost(RetailWorldSessionBoundary &boundary) : b(boundary) {}
    std::int32_t traceRand48() override { return b.o.random.lrand48(); } // PlayBulletTrace's lrand48
    // OnAnimate 0x2f064d over impacts[i] (vt+0x50, vt+0x34, vt+0x38, vt+0xd0).
    void impactSetVisible(std::size_t i, bool value) override { b.impact(i).root().setVisible(value); }
    void impactSetPosition(std::size_t i, const RetailEffectPoint &p) override { b.impact(i).root().setPosition(p); }
    void impactSetRotation(std::size_t i, const RetailActorHeadingQuaternion &q) override {
        b.impact(i).root().setRotation(q);
    }
    void impactUpdateAbsolutePosition(std::size_t i, bool recursive) override {
        b.impact(i).root().updateAbsolutePosition(recursive);
    }
    // 0x2f07de: getAnimators()->first (no empty-list test) ->getTimelineCtrl (vt+0x44); a NULL
    // controller ends; otherwise setLoop(false) (vt+0x40), jumpTo(+0x10) (vt+0xc), +8 = WepaonAnimCallback,
    // +0xc = impacts[i].
    bool impactRestartTimeline(std::size_t i) override {
        auto &scene = b.impact(i);
        if (scene.root().animatorCount() == 0)
            throw std::logic_error("BulletTraceManager::OnAnimate: impact " + std::to_string(i) +
                                   " has no animator; the original reads the empty list's head.");
        auto *timeline = retailFirstAnimatorTimeline(scene.root());
        if (!timeline)
            return false;
        timeline->setLoop(false);
        timeline->jumpTo(timeline->startTime());
        timeline->setCallback(retailWepaonAnimCallback, &scene.root());
        return true;
    }
    // render 0x2f09c5: getActiveCamera()->getAbsolutePosition(). The active camera is CameraManager's
    // node (+0x8), a parentless camera: its absolute translation is its position.
    RetailEffectPoint cameraAbsolutePosition() override { return b.o.camera.node.position; }
    void setMaterialAndIdentity() override {
        if (!b.material)
            throw std::logic_error("BulletTraceManager::render before the ctor's material (createBulletImpacts).");
        b.pendingMaterial = *b.material; // setMaterial(material), setTransform(ETS_WORLD, matrix4())
    }
    void drawTriangles(const std::array<RetailBulletTraceVertex, 24> &vertices, const std::array<std::uint16_t, 24> &indices,
                       std::uint32_t vertexCount, std::uint32_t primitiveCount) override {
        if (!b.pendingMaterial)
            throw std::logic_error("BulletTraceManager::render draws before its setMaterial.");
        RetailBulletTraceDraw draw;
        draw.material = *b.pendingMaterial;
        draw.vertices = vertices;
        draw.indices = indices;
        draw.vertexCount = vertexCount;
        draw.primitiveCount = primitiveCount;
        b.draws.push_back(draw);
    }
};

// ---------------------------------------------------------------- the manager's ISceneNode side
// BulletTraceManager::OnRegisterSceneNode 0x2f035d reaches its own ISceneNode words and the scene
// manager (+0x118) through this node (OG-338).
struct RetailWorldSessionBoundary::BulletSceneNode final : RetailBulletTraceSceneNode {
    // ISceneNode ctor 0x274215 (0x27424a movs r0, #1; 0x274338 str at +0x120): EAC_BOX. Neither
    // BulletTraceManager() 0x2f0f89 nor GS3DStuff::load calls setAutomaticCulling on the manager.
    std::int32_t culling = 1;
    std::int32_t automaticCulling() override { return culling; }             // 0x272a39: ldr [this, #0x120]
    void setAutomaticCulling(std::int32_t type) override { culling = type; } // 0x272a31: str [this, #0x120]
    // CSceneManager::registerNodeForRendering 0x2196fd, pass 6 (0x219724): isCulled (vt+0x174), then
    // the transparent list entry (0x219896, +0x1c4) that CCustomSceneManager::drawAll 0x2d87a9 sorts
    // and renders. The scene manager's render lists have no native owner: the transparent pass is
    // vulkan.cpp's flushTransparent, and no native drawAll reaches BulletTraceManager::render 0x2f09c5.
    [[noreturn]] void registerNodeForRendering(const void *, const void *, std::int32_t pass) override {
        throw std::logic_error("CSceneManager::registerNodeForRendering 0x2196fd (BulletTraceManager::OnRegisterSceneNode "
                               "0x2f035d, pass " + std::to_string(pass) +
                               "): the scene manager's transparent render list (+0x1c4, drawAll 0x2d87a9) is not "
                               "ported natively.");
    }
};

// ---------------------------------------------------------------- the boundary
RetailWorldSessionBoundary::RetailWorldSessionBoundary(const RetailWorldSessionBoundaryOwners &owners)
    : o(owners), bulletHost(std::make_unique<BulletHost>(*this)), bulletNode(std::make_unique<BulletSceneNode>()) {}

RetailWorldSessionBoundary::~RetailWorldSessionBoundary() = default;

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
    sky = SkyBoxNode{&box, retailSkyBoxRelative()};
    root.emplace_back(RetailSessionRootChild::skyBox, 0);
}

void RetailWorldSessionBoundary::addSunGlowBillboard() {
    if (glow.created)
        throw std::logic_error("GS3DStuff::load step 8 created a second sun glow billboard.");
    glow.created = true; // addBillboardSceneNode(NULL, ...): parent NULL is the root
    root.emplace_back(RetailSessionRootChild::sunGlowBillboard, 0);
}

void RetailWorldSessionBoundary::attachSunGlow(const RetailSunGlow &value) {
    if (!glow.created || glow.cameraChild)
        throw std::logic_error("Sun glow statements without step 8's addBillboardSceneNode.");
    glow.glow = &value;
    // The active camera's addChild: removed from the root's children, the camera's child.
    for (auto it = root.begin(); it != root.end(); ++it)
        if (it->first == RetailSessionRootChild::sunGlowBillboard) {
            root.erase(it);
            break;
        }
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
    root.emplace_back(RetailSessionRootChild::trailMesh, trails.size() - 1);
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
        auto scene = std::make_shared<RetailActorScene>(impactResource);
        o.animators.attachSceneAnimator(*scene, retailBulletImpactPath); // the constructScene(true) tail (OG-235)
        scene->root().setVisible(false); // vt+0x50
        o.graph.attachActor(scene);      // getRootSceneNode()->addChild (vt+0x6c)
        impacts.push_back(std::move(scene));
    }
}

RetailBulletTraceHost &RetailWorldSessionBoundary::bulletTraceHost() { return *bulletHost; }

RetailBulletTraceSceneNode &RetailWorldSessionBoundary::bulletManagerSceneNode() { return *bulletNode; }

void RetailWorldSessionBoundary::attachBulletManager(RetailBulletTraceManager &manager) {
    if (bullets)
        throw std::logic_error("GS3DStuff::load step 12 attached a second BulletTraceManager.");
    if (!material)
        throw std::logic_error("BulletTraceManager attached before its ctor's material and impacts.");
    bullets = &manager; // root addChild, drop: the root keeps it
    root.emplace_back(RetailSessionRootChild::bulletManager, 0);
}

std::vector<RetailBulletTraceDraw> RetailWorldSessionBoundary::takeBulletTraceDraws() {
    auto taken = std::move(draws);
    draws.clear();
    return taken;
}
