// OG-191 (cluster K02): RetailWorldSessionBoundary, the production RetailSessionBoundary and
// RetailBulletTraceHost (world_host_boundary.h).
//
// Always: CCommonGLDriver::setFog 0x2c54d1 against its execution under Unicorn
// (world_host_boundary_oracle.inc, port/build/reviews/OG-191/fog_oracle.py), the texture manager's getTexture
// contract, the sun-node search order, the scene-node statements of steps 7, 8 and 12, the
// orientation stores and the blockers.
//
// With `--assets <dir>`: the boundary over the retail data: the step-7/8 textures and the city's
// sun_dummy-node, the trail meshes over ./trail.tga, the eight ./beretta_flash.bdae impact scenes
// with their animator, and a BulletTraceManager frame (PlayBulletTrace, OnAnimate's impact
// statements and timeline restart, WepaonAnimCallback hiding the impact at the timeline's end, render's
// recorded draw).
#include "world_host_boundary.h"

#include "IFileStream.h"
#include "filesystem.h"
#include "retail_player_object.h"
#include "retail_scene.h"
#include "retail_visibility.h"
#include "world_session_strict_hosts.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class F> std::string rejection(F f) {
    try {
        f();
    } catch (const std::exception &e) {
        return e.what();
    }
    return {};
}

// ------------------------------------------------------------------ the setFog oracle
struct FogArgs {
    std::uint32_t color;
    int linear;
    float start, end, density;
    int pixel, range;
};
struct GlCall {
    int kind; // 1 glFogf, 2 glHint, 3 glFogfv
    std::uint32_t pname;
    std::array<float, 4> values;
};
struct FogCase {
    FogArgs in, fields;
    std::vector<GlCall> calls;
};
const FogCase fogCases[] = {
#include "world_host_boundary_oracle.inc"
};

// The GL context state the recorded calls leave (OpenGL ES 1.1 initial values).
struct GlFog {
    std::uint32_t mode = RetailVideoDriverFog::glExp, hint = RetailVideoDriverFog::glDontCare;
    float start = 0, end = 1, density = 1;
    std::array<float, 4> color{0, 0, 0, 0};
    void apply(const GlCall &call) {
        if (call.kind == 1 && call.pname == 0xb65)
            mode = static_cast<std::uint32_t>(call.values[0]);
        else if (call.kind == 1 && call.pname == 0xb63)
            start = call.values[0];
        else if (call.kind == 1 && call.pname == 0xb64)
            end = call.values[0];
        else if (call.kind == 1 && call.pname == 0xb62)
            density = call.values[0];
        else if (call.kind == 2 && call.pname == 0xc54)
            hint = static_cast<std::uint32_t>(call.values[0]);
        else if (call.kind == 3 && call.pname == 0xb66)
            color = call.values;
        else
            throw std::runtime_error("Unexpected GL fog call in the oracle");
    }
};

void fogOracle() {
    RetailVideoDriverFog fog;
    GlFog gl;
    for (const auto &c : fogCases) {
        fog.setFog(c.in.color, c.in.linear != 0, c.in.start, c.in.end, c.in.density, c.in.pixel != 0, c.in.range != 0);
        for (const auto &call : c.calls)
            gl.apply(call);
        require(fog.set && fog.color == c.fields.color && fog.linear == (c.fields.linear != 0) &&
                    fog.start == c.fields.start && fog.end == c.fields.end && fog.density == c.fields.density &&
                    fog.pixelFog == (c.fields.pixel != 0) && fog.rangeFog == (c.fields.range != 0),
                "CNullDriver::setFog 0x2bf7a5 fields equal the original's");
        require(fog.glMode == gl.mode && fog.glStart == gl.start && fog.glEnd == gl.end && fog.glDensity == gl.density &&
                    fog.glHint == gl.hint && std::memcmp(fog.glColor.data(), gl.color.data(), sizeof gl.color) == 0,
                "CCommonGLDriver::setFog 0x2c54d1 GL state equals the original's calls");
    }
    // The session's step-12 fog: SColor(255, 255, 218, 160): GL byte 0 (160) is red.
    const auto session = retailSessionFog(0);
    require(session.color == fogCases[0].in.color && session.start == fogCases[0].in.start &&
                session.end == fogCases[0].in.end && session.density == fogCases[0].in.density,
            "The oracle's first case is retailSessionFog(0)");
    std::cout << "setFog: " << std::size(fogCases) << " cases equal original execution\n";
}

// ------------------------------------------------------------------ in-memory resources
class MemoryStream final : public IFileStream {
  public:
    explicit MemoryStream(std::vector<unsigned char> b) : data(std::move(b)) {}
    unsigned long long size() const override { return data.size(); }
    bool canRead() const override { return true; }
    bool canWrite() const override { return false; }
    unsigned long long read(unsigned char *out, unsigned long long n) override {
        const auto count = std::min<unsigned long long>(n, data.size() - at);
        std::memcpy(out, data.data() + at, static_cast<std::size_t>(count));
        at += static_cast<std::size_t>(count);
        return count;
    }
    unsigned long long write(const unsigned char *, unsigned long long) override { return 0; }
    void seek(unsigned long long p) override { at = static_cast<std::size_t>(std::min<unsigned long long>(p, data.size())); }
    unsigned long long tell() const override { return at; }

  private:
    std::vector<unsigned char> data;
    std::size_t at = 0;
};

struct MemoryFiles final : FileSystemBase {
    std::map<std::string, std::vector<unsigned char>> memory;
    std::vector<std::string> opened;
    const char *getRootPath() const override { return ""; }
    const char *getResourcesPath() const override { return ""; }
    const char *getSaveFilesPath() const override { return ""; }
    void closeFile(IFileStream *&file) override {
        delete file;
        file = nullptr;
    }
    IFileStream *openFile(const char *) override { throw std::logic_error("FileSystemBase::openFile"); }
    IFileStream *openSavefile(const char *) override { throw std::logic_error("FileSystemBase::openSavefile"); }
    IFileStream *openResource(const char *name) override {
        opened.push_back(name);
        const auto found = memory.find(name);
        return found == memory.end() ? nullptr : new MemoryStream(found->second);
    }
};

// A 2x1 uncompressed 32-bit TGA, top-left origin.
std::vector<unsigned char> tga() {
    std::vector<unsigned char> b(18, 0);
    b[2] = 2;
    b[12] = 2;
    b[14] = 1;
    b[16] = 32;
    b[17] = 0x28;
    const unsigned char pixels[] = {1, 2, 3, 255, 4, 5, 6, 255};
    b.insert(b.end(), std::begin(pixels), std::end(pixels));
    return b;
}

// ------------------------------------------------------------------ the boundary's owners
struct Owners {
    FileSystemBase &files;
    RetailVideoDriverState driver;
    RetailCameraManager camera;
    RetailRandom48 random;
    RetailActorGraph graph;
    RetailColladaAnimatorDatabase animators;
    std::unique_ptr<CityAssets> city;
    std::shared_ptr<RetailPlayerObject> playerTest;
    std::int32_t context = 0;
    StrictScriptGameWorld scriptGameWorld;
    StrictMissionHost missionHost;
    StrictWantedHost wantedWorld;
    explicit Owners(FileSystemBase &f) : files(f), driver(f), animators(f) {}
    RetailWorldSessionBoundaryOwners owners() {
        return {files,      driver,     camera,  random,          graph,       animators,
                city,       playerTest, context, scriptGameWorld, missionHost, wantedWorld};
    }
};

CityNode node(const char *name, std::int32_t parent, std::array<float, 3> translation) {
    CityNode n{};
    n.name = name;
    n.parent = parent;
    n.translation = translation;
    n.rotation = {0, 0, 0, 1};
    n.scale = {1, 1, 1};
    return n;
}

void synthetic() {
    fogOracle();

    // CTextureManager::getTexture 0x2b8665: one identity per opened name, NULL for a missing file.
    MemoryFiles files;
    files.memory["a.tga"] = tga();
    RetailVideoDriverTextures textures(files);
    const auto a = textures.getTexture("./a.tga");
    require(a == 1 && textures.getTexture("a.tga") == a && textures.size() == 1 && files.opened.size() == 1,
            "getTexture: findTexture of the opened name returns the loaded texture");
    require(textures.texture(a) && textures.texture(a)->name == "a.tga" && textures.texture(a)->image.width == 2 &&
                textures.texture(a)->image.height == 1,
            "getTexture: the decoded texture");
    require(textures.getTexture("./missing.tga") == 0 && textures.getTexture("./missing.tga") == 0 &&
                textures.size() == 1 && files.opened.size() == 3 && !textures.texture(0) && !textures.texture(2),
            "getTexture: no file is NULL and adds nothing (the next call opens again)");
    require(!rejection([&] { textures.getTexture(nullptr); }).empty(), "getTexture(NULL) is refused");
    files.memory["bad.tga"] = {1, 2, 3};
    require(!rejection([&] { textures.getTexture("./bad.tga"); }).empty() && textures.size() == 1,
            "A stream the native decoder rejects throws, never NULL");

    // The boundary without a world.
    MemoryFiles empty;
    Owners w(empty);
    RetailWorldSessionBoundary b(w.owners());
    require(&b.scriptGameWorld() == &w.scriptGameWorld && &b.missionHost() == &w.missionHost &&
                &b.wantedWorld() == &w.wantedWorld,
            "The K28 / K30 / K32 callees are the constructor dependencies");
    require(rejection([&] { b.sunPosition(); }).find("city") != std::string::npos,
            "sunPosition before step 3 is refused (GS3DStuff::city NULL)");
    require(rejection([&] { b.playerContext(); }).find("s_player") != std::string::npos,
            "PlayerTest::GetPlayer() +428 before step 9 is refused");
    require(rejection([&] { b.decodePreloadSound(3); }).find("0x352f4d") != std::string::npos,
            "SoundManager::_getSoundData is the reported blocker");

    // Step 4's getSceneNodeFromUID: depth-first below the city node, parts in order.
    w.city = std::make_unique<CityAssets>();
    w.city->districts.resize(3);
    w.city->districts[0].scene.nodes = {node("road-node", -1, {1, 1, 1})};
    w.city->districts[1].scene.nodes = {node("r1", -1, {0, 0, 0}), node("r2", -1, {0, 0, 0}),
                                        node("sun_dummy-node", 1, {7, 8, 9}), node("sun_dummy-node", 0, {4, 5, 6})};
    w.city->districts[2].scene.nodes = {node("sun_dummy-node", -1, {1, 2, 3})};
    require(b.sunPosition() == RetailBillboardPoint{4, 5, 6} && b.sunNode() == &w.city->districts[1].scene.nodes[3],
            "getSceneNodeFromUID: the first node of a depth-first search, parts in loadCityPart order");

    // Step 7: the sky box's root statements.
    RetailSkyTextureState skyState;
    RetailSkyBox sky(1, skyState, 2, b.sunPosition());
    b.attachSkyBox(sky);
    require(b.skyBoxNode() && b.skyBoxNode()->sky == &sky && b.skyBoxNode()->relative == retailSkyBoxRelative() &&
                b.rootChildren().size() == 1 && b.rootChildren()[0].first == RetailSessionRootChild::skyBox,
            "attachSkyBox: root addChild, setRotation(-pi/2, 0, 0)");
    require(!rejection([&] { b.attachSkyBox(sky); }).empty(), "A second sky box is refused");
    // Step 8.
    const auto glow = retailCreateSunGlow(3, b.sunPosition());
    require(!rejection([&] { b.attachSunGlow(glow); }).empty(), "Sun glow statements need addBillboardSceneNode");
    b.addSunGlowBillboard();
    require(b.rootChildren().size() == 2 && b.rootChildren()[1].first == RetailSessionRootChild::sunGlowBillboard,
            "addBillboardSceneNode(NULL, ...) is a root child");
    b.attachSunGlow(glow);
    require(b.sunGlowNode().glow == &glow && b.sunGlowNode().cameraChild && b.rootChildren().size() == 1,
            "attachSunGlow: the active camera's addChild takes the glow from the root");

    // Step 12: Trail::CreateMeshSceneNode for TrailMgr::Init(4, 60, 0, 600, 25, 0.15).
    RetailTrailManager trails;
    retailLoadGs3dTrailManager(trails);
    for (std::size_t i = 0; i < trails.size(); ++i)
        b.createTrailMesh(trails.trail(i));
    require(b.trailMeshes().size() == 4 && b.rootChildren().size() == 5, "Four TrailMesh root children");
    // OG-366: the city node and the camera join the same list at their addChild; the camera only once.
    // OG-373: the city node is a live RetailCityScene's (one part: a -> b under its visual scene).
    CityAssets walkCity;
    walkCity.districts.resize(1);
    auto &part = walkCity.districts[0].scene;
    part.path = "part.bdae";
    part.nodes = {node("a", -1, {10, 0, 0}), node("b", 0, {0, 5, 0})};
    part.visualScenes.push_back({"scene", "scene", 0, 2});
    // b instantiates a light (AddXRef removes a childless collada::CSceneNode and CleanParents its parents).
    part.lightUids = {"light"};
    part.nodes[1].instances.push_back({});
    part.nodes[1].instances.back().kind = 4;
    part.nodes[1].instances.back().target = "light";
    RetailCityScene cityScene(walkCity);
    require(!rejection([&] { b.addCityNode(cityScene); }).empty(), "addCityNode needs loadCityPart's city node");
    require(cityScene.loadPart(0) && cityScene.hasCityNode(), "The first constructed part creates the city node");
    b.addCityNode(cityScene);
    b.addCameraNode();
    b.addCameraNode();
    require(b.rootChildren().size() == 7 && b.rootChildren()[5].first == RetailSessionRootChild::cityNode &&
                b.rootChildren()[6].first == RetailSessionRootChild::camera && w.graph.root().children().size() == 7 &&
                !rejection([&] { b.addCityNode(cityScene); }).empty(),
            "OG-366: addEmptySceneNode / addCameraSceneNode root children, appended in order");
    require(b.cameraAbsolute() && (*b.cameraAbsolute())[12] == 0.f && (*b.cameraAbsolute())[13] == 0.f &&
                (*b.cameraAbsolute())[14] == 0.f && !b.skyBoxNode()->absolute && !b.sunGlowNode().absolute,
            "OG-373: before the walk the camera's +0x24 is its ctor's (position (0, 0, 0)); no sky / glow value");
    // OG-373: the root walk runs each child's own OnAnimate in list order and completes: the sky box, the hidden
    // trail meshes, the city node's subtree (CEmptySceneNode -> CRootSceneNode -> collada::CSceneNode x3), then
    // the camera (its hidden sky-box sun, its sun glow).
    w.camera.node.position = {1, 2, 3};
    w.graph.animateRoot(3);
    const auto &rootNode = w.graph.root();
    const auto underRoot = [&](const RetailSceneMatrix &relative) {
        return rootNode.absoluteIdentityHint() ? relative : retailSceneMultiply(rootNode.absolute(), relative);
    };
    CityNode cameraTrs = node("camera", -1, {1, 2, 3});
    const auto cameraAbsolute = underRoot(retailSceneRelative(cameraTrs));
    require(b.skyBoxNode()->absolute && *b.skyBoxNode()->absolute == underRoot(retailSkyBoxRelative()),
            "OG-373: the sky box's updateAbsolutePosition under the root");
    require(b.cameraAbsolute() && *b.cameraAbsolute() == cameraAbsolute && (*b.cameraAbsolute())[12] == 1.f &&
                (*b.cameraAbsolute())[13] == 2.f && (*b.cameraAbsolute())[14] == 3.f,
            "OG-373: the camera's +0x24 is the root's times its position's relative");
    require(b.sunGlowNode().absolute &&
                *b.sunGlowNode().absolute == retailCameraChildAbsolute(cameraAbsolute, glow.position),
            "OG-373: the sun glow's +0x24 follows the camera's");
    const auto city = cityScene.cityNode();
    require(cityScene.lastWalk().size() == 6 && city.absolute && *city.absolute == underRoot(retailSceneIdentity) &&
                !city.changed && city.type == 0x79746d65,
            "OG-373: the city walk visits the city node, the part's root, its visual scene, both SNodes and the light");
    RetailBillboardMaterial expected;
    expected.setType(25);
    expected.state.setFlag(256, false);
    expected.state.setFlag(128, true);
    expected.state.setFlag(16, false);
    expected.state.setFlag(2, false);
    for (std::size_t i = 0; i < trails.size(); ++i) {
        const auto &mesh = b.trailMeshes()[i];
        require(mesh.trail == &trails.trail(i) && mesh.name == "TrailMesh" && mesh.automaticCulling == 0 &&
                    mesh.material.type == 25 && mesh.material.state.flags == expected.state.flags &&
                    mesh.material.state.dirtyFlags == expected.state.dirtyFlags && mesh.material.textures[0] == 0 &&
                    !mesh.trail->visible(),
                "Trail::CreateMeshSceneNode's node (./trail.tga is NULL without the file)");
    }
    require(!rejection([&] { b.createTrailMesh(trails.trail(0)); }).empty(), "A trail's second mesh node is refused");
    files.memory["trail.tga"] = tga();
    Owners withTexture(files);
    RetailWorldSessionBoundary textured(withTexture.owners());
    textured.createTrailMesh(trails.trail(0));
    textured.createTrailMesh(trails.trail(1));
    require(textured.trailMeshes()[0].material.textures[0] != 0 &&
                textured.trailMeshes()[1].material.textures[0] == textured.trailMeshes()[0].material.textures[0] &&
                (textured.trailMeshes()[0].material.state.dirtyFlags & 2) != 0,
            "setMaterialTexture(0, getTexture(./trail.tga)): one texture for every trail");

    // Fog / orientation.
    b.applyFog(retailSessionFog(20000));
    require(w.driver.fog.set && w.driver.fog.linear && w.driver.fog.start == 7000.f && w.driver.fog.end == 30000.f &&
                w.driver.fog.glHint == RetailVideoDriverFog::glFastest,
            "applyFog: CCommonGLDriver::setFog of the session fog");
    require(!w.driver.orientation.orientation3D && !w.driver.orientation.ortho, "Orientation unset before step 12");
    b.applyOrientation(0, 0);
    require(w.driver.orientation.orientation3D == 0 && w.driver.orientation.ortho == 0,
            "setOrientation3D(0) +0x4c0, setOrthoOrientation(0) +0x4bc");

    // BulletTraceManager() 0x2f0f89: the material, then the impact scenes (no file here).
    const auto material = retailBulletTraceMaterial();
    RetailBillboardMaterial plain;
    require(material.type == 13 && (material.state.dirtyFlags & 1) != 0 && material.state.flags != plain.state.flags,
            "BulletTraceManager material: type 13 and flags 2, 256, 512, 1024 cleared");
    auto &host = b.bulletTraceHost();
    require(!rejection([&] { host.impactSetVisible(0, true); }).empty() &&
                !rejection([&] { host.setMaterialAndIdentity(); }).empty(),
            "Impact and render statements before the ctor are refused");
    RetailBulletTraceManager manager(host);
    require(!rejection([&] { b.attachBulletManager(manager); }).empty(), "attachBulletManager needs the ctor's impacts");
    require(!rejection([&] { b.createBulletImpacts(); }).empty(),
            "constructScene of a missing ./beretta_flash.bdae (the original dereferences NULL) throws");
    // lrand48 is the application stream.
    RetailRandom48 reference;
    require(host.traceRand48() == reference.lrand48() && host.traceRand48() == reference.lrand48(),
            "traceRand48 is the application lrand48 stream");
    w.camera.node.position = {1, 2, 3};
    require(host.cameraAbsolutePosition() == RetailEffectPoint{1, 2, 3}, "The active camera is CameraManager's node");
    std::cout << "K02 synthetic checks passed\n";
}

// ------------------------------------------------------------------ retail data
void retail(const std::filesystem::path &directory) {
    ResourceFileSystem files(directory);
    Owners w(files);
    // Step 3's city part that holds the sun node (santa_monica.bdae, SKY.md).
    w.city = std::make_unique<CityAssets>();
    w.city->districts.resize(1);
    w.city->districts[0].scene = loadCityScene(files, "santa_monica.bdae");
    RetailWorldSessionBoundary b(w.owners());
    const auto sky = b.texture(retailSkyBoxTexturePath), sun = b.texture(retailSkyBoxSunTexturePath),
               glow = b.texture(retailSunGlowTexturePath);
    const auto *skyTexture = w.driver.textures.texture(sky);
    require(skyTexture && w.driver.textures.texture(sun) && w.driver.textures.texture(glow) && sky != sun &&
                sun != glow && b.texture("backgroundTex.tga") == sky,
            "The step-7/8 textures load from the retail data");
    const auto position = b.sunPosition();
    std::cout << "textures: backgroundTex.tga " << skyTexture->image.width << 'x' << skyTexture->image.height
              << ", sun_dummy-node (" << position[0] << ", " << position[1] << ", " << position[2] << ")\n";
    require(position[0] == -70649.f && std::abs(position[1] + 88895.8f) < 0.05f && std::abs(position[2] - 7196.5f) < 0.05f,
            "santa_monica.bdae sun_dummy-node at (-70649, -88895.8, 7196.5) (SKY.md)");

    RetailTrailManager trails;
    retailLoadGs3dTrailManager(trails);
    for (std::size_t i = 0; i < trails.size(); ++i)
        b.createTrailMesh(trails.trail(i));
    const auto *trailTexture = w.driver.textures.texture(b.trailMeshes()[0].material.textures[0]);
    std::cout << "trail.tga: " << (trailTexture ? "loaded" : "NULL (no such retail file)") << '\n';

    // BulletTraceManager over the boundary.
    RetailBulletTraceManager manager(b.bulletTraceHost());
    b.createBulletImpacts();
    b.attachBulletManager(manager);
    // OG-366: the root's one Children list: the four trail meshes, the eight impact scenes (BulletTraceManager()'s
    // root addChild), then the manager (load step 12's root addChild 0x2e03a0).
    const auto &rootList = w.graph.root().children();
    bool listOrder = rootList.size() == 13 && b.rootChildren().size() == 5 &&
                     b.rootChildren()[4].first == RetailSessionRootChild::bulletManager &&
                     rootList[12]->rootChild() && !rootList[11]->rootChild();
    for (std::size_t i = 0; listOrder && i < 4; ++i)
        listOrder = rootList[i]->rootChild() && b.rootChildren()[i].first == RetailSessionRootChild::trailMesh;
    for (std::size_t i = 0; listOrder && i < 8; ++i)
        listOrder = rootList[4 + i] == &b.bulletImpacts()[i]->root();
    require(b.bulletImpacts().size() == 8 && listOrder && b.bulletManager() == &manager,
            "Eight ./beretta_flash.bdae scenes are root children; the manager is attached");
    // OG-366: the root walk (updateScene's root OnAnimate) over that list: the hidden trail meshes return
    // (ISceneNode::OnAnimate 0x273340), the hidden impacts return, the manager's OnAnimate 0x2f064d runs.
    w.graph.animateRoot(5);
    for (const auto &impact : b.bulletImpacts())
        require(!impact->root().visible() && impact->root().parent() == &w.graph.root(),
                "Each impact is hidden under the root");
    std::cout << "impacts: " << b.bulletImpacts()[0]->nodes().size() << " nodes, "
              << b.bulletImpacts()[0]->root().animatorCount() << " animator(s) each\n";

    manager.playBulletTrace({0, 0, 0}, {0, 1000, 0}, false, {0, 0, 1});
    require(manager.active() == 1, "PlayBulletTrace records a trace");
    w.camera.node.position = {500, 0, 100};
    manager.render();
    auto draws = b.takeBulletTraceDraws();
    require(draws.size() == 1 && draws[0].vertexCount == 3 && draws[0].primitiveCount == 1 &&
                draws[0].material.type == 13 && draws[0].world == retailSceneIdentity &&
                draws[0].vertices[0].position == manager.vertices()[0].position && b.bulletTraceDraws().empty(),
            "render: setMaterial, identity world transform, one triangle");
    // OG-338 / OG-343: OnRegisterSceneNode 0x2f035d over the manager's ISceneNode side. The ISceneNode
    // ctor's EAC_BOX word; an active trace saves it, sets EAC_OFF (isCulled: not culled), registers pass 6
    // (CCustomSceneManager 0x2d7b99 -> CSceneManager 0x2196fd: the transparent list) and restores it.
    auto &node = b.bulletManagerSceneNode();
    auto &scene = b.sceneManager();
    require(node.automaticCulling() == 1, "The manager's +0x120 word is the ISceneNode ctor's EAC_BOX");
    b.bulletManagerOnRegisterSceneNode();
    require(node.automaticCulling() == 1 && scene.registrationCalls() == 1 && scene.rejectedRegistrations() == 0 &&
                scene.transparentList().size() == 1 && scene.transparentList()[0].node == &b.bulletManagerRenderNode() &&
                !scene.transparentList()[0].data && !scene.transparentList()[0].material &&
                scene.transparentList()[0].distance == 0.f && scene.transparentList()[0].layer == 0 &&
                scene.solidList().empty() && !scene.transparentSorted(),
            "OnRegisterSceneNode: one pass-6 transparent entry (distance from the (0, 0, 0) +0x230), culling restored");
    // drawAll 0x2d87a9 reaches the active camera's OnRegisterSceneNode first: the production camera
    // (the CameraManager node) has no native driver-transform owner.
    struct Host final : RetailSceneDrawAllHost {
        RetailWorldSessionBoundary &b;
        std::vector<std::string> calls;
        explicit Host(RetailWorldSessionBoundary &boundary) : b(boundary) {}
        bool hasVideoDriver() override { return true; }
        void setDepthRange(float n, float f) override { calls.push_back("depth " + std::to_string(n) + " " + std::to_string(f)); }
        void setOption(std::uint32_t option, bool value) override {
            calls.push_back("option " + std::to_string(option) + " " + std::to_string(value));
        }
        void drawStencilShadow(bool, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t) override {
            calls.push_back("stencil");
        }
        void registerSceneNodes(RetailSceneManager &) override { b.bulletManagerOnRegisterSceneNode(); }
        std::int32_t windowWidth() override { return 1280; }
    } host(b);
    bool cameraStop = false;
    try {
        scene.drawAll(host);
    } catch (const std::logic_error &e) {
        cameraStop = std::string(e.what()).find("CCameraSceneNode::OnRegisterSceneNode 0x256fbd") != std::string::npos;
    }
    require(cameraStop && scene.transparentList().size() == 1, "drawAll stops at the production camera's OnRegisterSceneNode");
    bool driverStop = false;
    try {
        scene.drawAll(b.sceneDrawAllHost());
    } catch (const std::logic_error &e) {
        driverStop = std::string(e.what()).find("CCommonGLDriver::setDepthRange 0x2c50d9") != std::string::npos;
    }
    require(driverStop && scene.transparentList().size() == 1, "The production drawAll host stops at setDepthRange");
    // OG-366: CCustomSceneManager::OnRegisterSceneNode 0x2d7a59 over the collectAllNodes snapshot of the root's one
    // list: none taken yet (empty); after a collect, the hidden trail meshes return (0x259c3c) and the first impact
    // node (an actor node) stops.
    const auto callsBefore = scene.registrationCalls();
    b.sceneDrawAllHost().registerSceneNodes(scene);
    w.graph.collectAllNodes();
    require(w.graph.collectedNodes().size() > 5 && w.graph.collectedNodes()[0]->rootChild() &&
                rejection([&] { b.sceneDrawAllHost().registerSceneNodes(scene); }).find("RetailActorSceneDraw") !=
                    std::string::npos &&
                scene.registrationCalls() == callsBefore,
            "OG-366: OnRegisterSceneNode walks the collected list in order and stops at an actor node");
    struct TestCamera final : RetailSceneActiveCamera {
        RetailBatchVector position;
        void onRegisterSceneNode(RetailSceneManager &) override {}
        RetailBatchVector absolutePosition() override { return position; }
    } testCamera;
    testCamera.position = w.camera.node.position;
    auto *productionCamera = scene.activeCamera();
    scene.setActiveCamera(&testCamera);
    scene.drawAll(host);
    scene.setActiveCamera(productionCamera);
    draws = b.takeBulletTraceDraws();
    require(draws.size() == 2 && draws[0].vertexCount == 3 && draws[1].vertexCount == 3 &&
                scene.transparentList().empty() && scene.transparentSorted() &&
                scene.currentRenderPass() == RetailSceneRenderPass::none && scene.drawnAttribute() == 0 &&
                scene.cameraWorldPosition() == RetailBatchVector{500.f, 0.f, 100.f} && node.automaticCulling() == 1,
            "drawAll: the drawAll-time registration (distance 260000) sorts before the earlier one; both render "
            "through BulletTraceManager::render");
    require(host.calls.size() == 6 && host.calls[2] == "depth 0.000000 0.800000" && host.calls[3] == "option 64 0" &&
                host.calls[4] == "depth 1.000000 1.000000" && host.calls[5] == "depth 0.000000 0.800000",
            "drawAll's driver calls: setDepthRange(0, 0.8), setOption(0x40, false), the sky-box depth range");
    bool restarted = false;
    for (int frame = 0; frame < 16 && manager.active(); ++frame)
        b.bulletManagerOnAnimate();
    auto &impact = *b.bulletImpacts()[0];
    require(manager.active() == 0 && impact.root().visible() && impact.root().position() == RetailEffectPoint{0, 1000, 0},
            "OnAnimate at the trace's end shows impact 0 at its target");
    b.bulletManagerOnRegisterSceneNode(); // activeTraces 0: 0x2f036a ble, nothing registers
    require(node.automaticCulling() == 1 && scene.transparentList().empty() && scene.registrationCalls() == 2,
            "OnRegisterSceneNode with no trace leaves the culling word and registers nothing");
    restarted = impact.root().animatorCount() > 0;
    if (restarted) {
        // The restarted timeline runs once (setLoop(false)); its end calls WepaonAnimCallback.
        for (std::uint32_t t = 0; t <= 5000 && impact.root().visible(); t += 33)
            impact.root().onAnimate(t);
        require(!impact.root().visible(), "WepaonAnimCallback hides the impact at the timeline's end");
    }
    std::cout << "frame: impact 0 shown at (0, 1000, 0)" << (restarted ? ", hidden again by WepaonAnimCallback" : "")
              << '\n';
}
} // namespace

int main(int argc, char **argv) {
    try {
        synthetic();
        if (argc >= 3 && std::string(argv[1]) == "--assets")
            retail(argv[2]);
        std::cout << "World host boundary checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
