// OG-191 (cluster K02): RetailWorldSessionBoundary, the production RetailSessionBoundary and
// RetailBulletTraceHost (world_host_boundary.h).
//
// Always: CCommonGLDriver::setFog 0x2c54d1 against its execution under Unicorn
// (world_host_boundary_oracle.inc, port/build/reviews/OG-191/fog_oracle.py), the texture manager's getTexture
// contract, the sun-node search order, the scene-node statements of steps 7, 8 and 12, the
// orientation stores and the blockers. OG-377: CCameraSceneNode::OnRegisterSceneNode 0x256fbd / render 0x256324
// against their execution under Unicorn (world_host_camera_register_original.inc,
// port/build/reviews/OG-377/og377_camera_register.py), and CCustomSceneManager::drawAll on the production host.
//
// With `--assets <dir>`: the boundary over the retail data: the step-7/8 textures and the city's
// sun_dummy-node, the trail meshes over ./trail.tga, the eight ./beretta_flash.bdae impact scenes
// with their animator, and a BulletTraceManager frame (PlayBulletTrace, OnAnimate's impact
// statements and timeline restart, WepaonAnimCallback hiding the impact at the timeline's end, render's
// recorded draw).
#include "world_host_boundary.h"

#include "IFileStream.h"
#include "bres_texture.h"
#include "filesystem.h"
#include "retail_material_renderer.h"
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
    // OG-377: drawAll's application owners (the option word's setOption calls, sWindowWidth, the screen).
    std::vector<std::pair<std::uint32_t, bool>> options;
    std::array<std::int32_t, 2> screen{1280, 720};
    explicit Owners(FileSystemBase &f) : files(f), driver(f), animators(f) {}
    RetailWorldSessionBoundaryOwners owners() {
        return {files,
                driver,
                camera,
                random,
                graph,
                animators,
                city,
                playerTest,
                context,
                scriptGameWorld,
                missionHost,
                wantedWorld,
                [this](std::uint32_t option, bool value) { options.emplace_back(option, value); },
                1280,
                [this] { return screen; }};
    }
};

// ------------------------------------------------------------------ OG-377: CCameraSceneNode::OnRegisterSceneNode
// world_host_camera_register_original.inc (port/build/reviews/OG-382/og382_camera_register.py, extending OG-377's
// og377_camera_register.py): the original SViewFrustum ctor, recalculateProjectionMatrix (driver
// Orientation3DProjectionTransform 0x2bfe71 under `projOrientation`), OnRegisterSceneNode 0x256fbd (real lookAt, driver
// Orientation3DViewTransform / getOrientation3D under `orientation`, setTransformState, recalculateViewArea) and render
// 0x256324. `registerFov` / `registerAspect` are the node's +0x168 / +0x16c words at the registration, written after
// the recalculation without one (OG-382: the registration reads the stored +0x284, not them).
struct CameraRegisterRow {
    const char *name;
    std::array<std::uint32_t, 3> position, target, up;
    std::uint32_t fov, aspect, nearValue, farValue;
    std::int32_t orientation, visible, active, unchanged, registrations;
    std::array<std::uint32_t, 3> cameraPosition;
    std::array<std::uint32_t, 24> planes;
    std::array<std::uint32_t, 6> box;
    std::array<std::uint32_t, 16> view, projection, viewProjection;
    std::int32_t registeredSelf, material, data, pass;
    std::int32_t transforms;
    std::array<std::uint32_t, 17> first, second; // setTransform: the 16 matrix words, then the state
    std::int32_t projOrientation;                 // OG-382: getOrientation3D at recalculateProjectionMatrix
    std::uint32_t registerFov, registerAspect;    // OG-382: +0x168 / +0x16c at OnRegisterSceneNode
};
const CameraRegisterRow cameraRegisterRows[] = {
#include "world_host_camera_register_original.inc"
};

std::uint32_t bitsOf(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}
float floatOf(std::uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}
template <std::size_t N> bool sameBits(const std::array<float, N> &values, const std::uint32_t *words) {
    for (std::size_t i = 0; i < N; ++i)
        if (bitsOf(values[i]) != words[i])
            return false;
    return true;
}

void cameraRegisterOracle() {
    std::size_t replayed = 0;
    for (const auto &row : cameraRegisterRows) {
        if (!row.visible) {
            // The CameraManager camera is never hidden; the original's +0x12c gate leaves the ViewArea untouched.
            require(row.unchanged == 1 && row.registrations == 0, std::string(row.name) + ": hidden camera returns");
            continue;
        }
        // The aspect is the screen's width / height (one float division, as the oracle's).
        const auto screenFor = [&row](std::uint32_t aspect) -> std::array<std::int32_t, 2> {
            if (aspect == bitsOf(1280.f / 720.f))
                return {1280, 720};
            if (aspect == bitsOf(3.f / 2.f))
                return {3, 2};
            if (aspect == bitsOf(5.f / 3.f))
                return {5, 3};
            throw std::runtime_error(std::string(row.name) + ": no screen for the aspect");
        };
        MemoryFiles files;
        Owners w(files);
        w.screen = screenFor(row.aspect);
        RetailWorldSessionBoundary b(w.owners());
        // OG-382: the projection is recalculated under the driver's +0x4c0 at that call (projOrientation): load step
        // 5's addCameraNode (onChangedSceneManager 0x257169: the screen aspect, a recalculation), then the node's
        // setters, each a recalculation; the last one has the row's inputs.
        b.applyOrientation(row.projOrientation, 0);
        b.addCameraNode();
        auto &node = w.camera.node;
        node.setNearValue(floatOf(row.nearValue));
        node.setFarValue(floatOf(row.farValue));
        node.setFov(floatOf(row.fov));
        const auto &kept = b.cameraProjection();
        require(kept && kept->recalculations == 4 && kept->orientation3D == row.projOrientation &&
                    bitsOf(kept->aspect) == row.aspect && sameBits(kept->matrix, row.projection.data()),
                std::string(row.name) + ": recalculateProjectionMatrix's +0x284 (Orientation3DProjectionTransform "
                                        "0x2bfe71 under getOrientation3D " +
                    std::to_string(row.projOrientation) + ") matches the original's words");
        node.position = {floatOf(row.position[0]), floatOf(row.position[1]), floatOf(row.position[2])};
        node.target = {floatOf(row.target[0]), floatOf(row.target[1]), floatOf(row.target[2])};
        node.up = {floatOf(row.up[0]), floatOf(row.up[1]), floatOf(row.up[2])};
        // The FOV / aspect at the registration, changed without a recalculation: a plain field store (no setFOV) and
        // a new screen size (+0x16c is written only by onChangedSceneManager).
        node.fov = floatOf(row.registerFov);
        w.screen = screenFor(row.registerAspect);
        w.graph.animateRoot(0); // the camera's OnAnimate stores +0x24 (getAbsolutePosition's source)
        b.applyOrientation(row.orientation, 0);
        auto &scene = b.sceneManager();
        struct Other final : RetailSceneActiveCamera {
            void onRegisterSceneNode(RetailSceneManager &) override {}
            RetailBatchVector absolutePosition() override { return {0, 0, 0}; }
        } other;
        if (!row.active)
            scene.setActiveCamera(&other);
        const auto sameViewArea = [&row](const RetailVisibilityFrustum &f) {
            std::array<float, 24> planes{};
            for (std::size_t p = 0; p < 6; ++p)
                for (std::size_t k = 0; k < 4; ++k)
                    planes[p * 4 + k] = f.planes[p][k];
            const std::array<float, 6> box{f.boundingBox.minimum[0], f.boundingBox.minimum[1], f.boundingBox.minimum[2],
                                           f.boundingBox.maximum[0], f.boundingBox.maximum[1], f.boundingBox.maximum[2]};
            return sameBits(f.cameraPosition, row.cameraPosition.data()) && sameBits(planes, row.planes.data()) &&
                   sameBits(box, row.box.data()) && sameBits(f.view, row.view.data()) &&
                   sameBits(f.projection, row.projection.data()) && sameBits(f.viewProjection, row.viewProjection.data());
        };
        b.cameraOnRegisterSceneNode();
        const auto &f = b.cameraViewFrustum();
        require(f.has_value(), std::string(row.name) + ": OnRegisterSceneNode stores the ViewArea");
        require(sameViewArea(*f),
                std::string(row.name) + ": the ViewArea (cameraPosition, planes, box, VIEW, PROJECTION, VIEW_PROJECTION) "
                                        "matches the original's words");
        require(b.cameraProjection()->recalculations == 4,
                std::string(row.name) + ": OnRegisterSceneNode does not recalculate the projection");
        const auto &cameras = scene.cameraList();
        require(static_cast<std::int32_t>(cameras.size()) == row.registrations &&
                    (cameras.empty() || (row.registeredSelf == 1 && cameras[0].node == &b.cameraRenderNode() &&
                                         !cameras[0].data && row.material == 0 && row.data == 0 && row.pass == 0)),
                std::string(row.name) + ": registerNodeForRendering(this, NULL, NULL, ESNRP_CAMERA) only as the active "
                                        "camera");
        b.cameraRenderNode().render(nullptr);
        const auto &t = w.driver.transforms;
        require(row.transforms == 2 && t.calls == std::vector<std::int32_t>{2, 0} && row.first[16] == 2 &&
                    row.second[16] == 0 && sameBits(*t.matrices[2], row.first.data()) &&
                    sameBits(*t.matrices[0], row.second.data()),
                std::string(row.name) + ": render's setTransform(ETS_PROJECTION), setTransform(ETS_VIEW)");
        ++replayed;
    }
    require(replayed == std::size(cameraRegisterRows) - 1, "OG-377: every visible camera row replays");
    std::cout << "OG-377 / OG-382 CCameraSceneNode::recalculateProjectionMatrix / OnRegisterSceneNode / render: "
              << replayed << " original rows match\n";
}

// OG-382: the projection the CameraManager camera keeps (+0x284) through the session: the owner the boundary installs
// at load step 5, the recalculations of the node's setters, and the registration's read of the kept matrix.
void storedProjection() {
    MemoryFiles files;
    Owners w(files);
    auto &node = w.camera.node;
    {
        RetailWorldSessionBoundary b(w.owners());
        require(!b.cameraProjection() && !node.recalculateProjectionMatrix,
                "OG-382: no camera projection before load step 5 adds the camera");
        node.setFarValue(8500.f); // no scene owner yet: the store only
        require(node.farValue == 8500.f && !b.cameraProjection(), "OG-382: a setter with no projection owner stores");
        node.setFarValue(retailCameraInitialFar);
        require(w.driver.orientation.orientation3D == 0 && w.driver.orientation.ortho == 0,
                "OG-382: the driver ctor's 0 (0x2ca9ec / 0x2ca9f2) before any setOrientation3D");
        b.addCameraNode();
        const float aspect = 1280.f / 720.f;
        auto expected = retailVisibilityPerspective(node.fov, aspect, node.nearValue, node.farValue);
        require(b.cameraProjection() && b.cameraProjection()->recalculations == 1 &&
                    b.cameraProjection()->orientation3D == 0 && b.cameraProjection()->aspect == aspect &&
                    b.cameraProjection()->matrix == expected && node.recalculateProjectionMatrix,
                "OG-382: addCameraNode: onChangedSceneManager's aspect and recalculation under the ctor's orientation 0");
        // Load step 5's setFarValue(9000).
        node.setFarValue(9000.f);
        expected = retailVisibilityPerspective(node.fov, aspect, node.nearValue, 9000.f);
        require(b.cameraProjection()->recalculations == 2 && b.cameraProjection()->matrix == expected,
                "OG-382: setFarValue recalculates the projection");
        // An orientation and screen change after it: the kept projection does not follow.
        b.applyOrientation(1, 1);
        w.screen = {800, 480};
        require(b.cameraProjection()->recalculations == 2 && b.cameraProjection()->orientation3D == 0 &&
                    b.cameraProjection()->matrix == expected && b.cameraProjection()->aspect == aspect,
                "OG-382: setOrientation3D and a screen change leave +0x284 and +0x16c");
        w.graph.animateRoot(0);
        b.cameraOnRegisterSceneNode();
        require(b.cameraViewFrustum() && b.cameraViewFrustum()->projection == expected,
                "OG-382: OnRegisterSceneNode under orientation 1 reads the projection recalculated under 0");
        // FPSCamera::zoom's CameraManager::setFOV(22) 0x331d8d: a recalculation under orientation 1 (0x2bfe71's atanf
        // branch), at the aspect onChangedSceneManager stored.
        w.camera.setFov(22);
        expected = retailVisibilityPerspective(node.fov, aspect, node.nearValue, node.farValue);
        retailOrientation3DProjectionTransform(expected, 1);
        require(b.cameraProjection()->recalculations == 3 && b.cameraProjection()->orientation3D == 1 &&
                    b.cameraProjection()->matrix == expected &&
                    expected != retailVisibilityPerspective(node.fov, aspect, node.nearValue, node.farValue),
                "OG-382: setFOV recalculates under the orientation now in effect");
        b.cameraOnRegisterSceneNode();
        b.cameraRenderNode().render(nullptr);
        require(b.cameraViewFrustum()->projection == expected && *w.driver.transforms.matrices[2] == expected,
                "OG-382: OnRegisterSceneNode and render's setTransform(ETS_PROJECTION) use the kept +0x284");
    }
    require(!node.recalculateProjectionMatrix, "OG-382: the session's projection owner leaves with the boundary");
    node.setFov(0.5f);
    require(node.fov == 0.5f, "OG-382: after the session the setters store only");
    std::cout << "OG-382 stored camera projection checks passed\n";
}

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
    // OG-535: loadTextureFromFile 0x2b7d31 without an image: "Could not load texture" (0x2b8758), NULL, nothing added.
    files.memory["bad.tga"] = {1, 2, 3};
    require(textures.getTexture("./bad.tga") == 0 && textures.getTexture("./bad.tga") == 0 && textures.size() == 1 &&
                files.opened.size() == 5,
            "getTexture: a stream that does not decode is NULL and adds nothing (the next call opens again)");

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
    {
        // OG-387 (review): CustomSkyBoxSceneNode::OnRegisterSceneNode 0x2f8495 (vtable 0x4aa988 vt+0x10) on its own
        // boundary (its entry stays listed: no drawAll follows here): registerNodeForRendering(this, NULL, NULL,
        // ESNRP_SKY_BOX) (0x2f84ba), pass 2's +0x19c push (0x2197bc, no isCulled). OG-391: render 0x2f9591 reads the
        // node's +0x24 (getAbsoluteTransformation), which no root walk stored yet: a strict stop before any driver call.
        MemoryFiles skyFiles;
        Owners sw(skyFiles);
        RetailWorldSessionBoundary sb(sw.owners());
        RetailSkyTextureState skyBoxState;
        RetailSkyBox skyBox(1, skyBoxState, 2, RetailBillboardPoint{4, 5, 6});
        sb.attachSkyBox(skyBox);
        RetailSceneRootChild *skyChild = nullptr;
        for (auto *entry : sw.graph.root().children())
            if (!skyChild && entry->rootChild())
                skyChild = entry->rootChild();
        require(skyChild && sb.rootChildren().size() == 1, "OG-387: the sky box is the rig's one root child");
        skyChild->onRegisterSceneNode();
        const auto &manager = sb.sceneManager();
        require(manager.skyBoxList().size() == 1 && manager.skyBoxList()[0].node == &sb.skyBoxRenderNode() &&
                    !manager.skyBoxList()[0].data && manager.solidList().empty() && manager.transparentList().empty() &&
                    manager.cameraList().empty(),
                "OG-387: CustomSkyBoxSceneNode::OnRegisterSceneNode 0x2f8495 registers (this, NULL, NULL, 2)");
        const auto flushes = sw.driver.dynamicBatch.flushes;
        // OG-400: no active camera (+0x22c NULL before load step 5's CameraManager): render returns at 0x2f95c4.
        require(rejection([&] { sb.skyBoxRenderNode().render(nullptr); }).empty() && sb.takeVertexDraws().empty() &&
                    sw.driver.transforms.calls.empty() && sw.driver.dynamicBatch.flushes == flushes &&
                    !sb.sceneManager().activeCamera(),
                "OG-400: CustomSkyBoxSceneNode::render 0x2f9591 without an active camera returns before any driver call");
        sb.addCameraNode(); // step 5: addCameraSceneNode's setActiveCamera (0x218a9a)
        require(sb.sceneManager().activeCamera() != nullptr, "OG-400: addCameraNode makes the camera active");
        require(rejection([&] { sb.skyBoxRenderNode().render(nullptr); })
                        .find("CustomSkyBoxSceneNode::render 0x2f9591 (getAbsoluteTransformation)") != std::string::npos &&
                    sb.takeVertexDraws().empty() && sw.driver.transforms.calls.empty() &&
                    sw.driver.dynamicBatch.flushes == flushes,
                "OG-391: CustomSkyBoxSceneNode::render 0x2f9591 before the sky box's first OnAnimate is a strict stop");
    }
    // Step 8.
    auto glow = retailCreateSunGlow(3, b.sunPosition());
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
    part.lights = {CityLight{"light"}};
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
    // OG-382: before load step 12 the driver holds its ctor's 0 (CCommonGLDriver 0x2ca884: +0x4bc at 0x2ca9ec, +0x4c0
    // at 0x2ca9f2).
    require(w.driver.orientation.orientation3D == 0 && w.driver.orientation.ortho == 0,
            "OG-382: the driver ctor's 0 orientation before step 12");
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
    // OG-377 (OG-373 review F2): getAbsolutePosition is the camera's stored +0x24 (the last root walk's), not its
    // position.
    w.camera.node.position = {4, 5, 6};
    require(host.cameraAbsolutePosition() == RetailEffectPoint{1, 2, 3},
            "The active camera's getAbsolutePosition is its stored +0x24");
    // OG-377: CCustomSceneManager::drawAll 0x2d87a9 on the production host: setDepthRange(0, 0.8), setOption(0x40,
    // false), the camera's OnRegisterSceneNode (ViewArea + ESNRP_CAMERA), the manager's OnRegisterSceneNode (no
    // collect yet: nothing), the camera pass (render: PROJECTION then VIEW), the sky-box depth range, back to (0, 0.8).
    auto &scene = b.sceneManager();
    w.graph.animateRoot(4); // the walk stores the camera's +0x24 at (4, 5, 6)
    scene.drawAll(b.sceneDrawAllHost());
    const auto &frustum = b.cameraViewFrustum();
    RetailVisibilityCamera camera;
    camera.position = {4, 5, 6};
    camera.target = w.camera.node.target;
    camera.up = w.camera.node.up;
    camera.fovRadians = w.camera.node.fov;
    camera.nearValue = w.camera.node.nearValue;
    camera.farValue = w.camera.node.farValue;
    camera.aspect = 1280.f / 720.f;
    const auto drawn = retailVisibilityFrustum(camera);
    require(frustum && frustum->planes == drawn.planes && frustum->boundingBox == drawn.boundingBox &&
                frustum->view == drawn.view && frustum->projection == drawn.projection &&
                scene.cameraWorldPosition() == RetailBatchVector{4, 5, 6} && scene.cameraList().empty() &&
                scene.currentRenderPass() == RetailSceneRenderPass::none && scene.registrationCalls() == 1,
            "OG-377: drawAll stores the camera's ViewArea (OG-369) and renders its ESNRP_CAMERA entry");
    require(w.driver.depthRange.calls == 3 && w.driver.depthRange.zNear == 0.f &&
                w.driver.depthRange.zFar == 0.8f && w.options.size() == 1 &&
                w.options[0] == std::pair<std::uint32_t, bool>{0x40, false} &&
                w.driver.transforms.calls == std::vector<std::int32_t>{2, 0} &&
                *w.driver.transforms.matrices[2] == drawn.projection && *w.driver.transforms.matrices[0] == drawn.view,
            "OG-377: drawAll's driver rows: three setDepthRange calls ending at (0, 0.8), setOption(0x40, false), the "
            "camera's PROJECTION and VIEW transforms");
    {
        // OG-286b: the same rows in the driver's call order: setDepthRange(0, 0.8), the camera pass's PROJECTION and
        // VIEW (their matrices), the sky-box pass's (1, 1) and back to (0, 0.8).
        using Kind = RetailVideoDriverCall::Kind;
        const auto calls = b.takeDriverCalls();
        const auto n = calls.size();
        require(n >= 5 && calls[n - 5].kind == Kind::depthRange && calls[n - 5].zNear == 0.f &&
                    calls[n - 5].zFar == 0.8f && calls[n - 4].kind == Kind::projection &&
                    calls[n - 4].matrix == drawn.projection && calls[n - 3].kind == Kind::view &&
                    calls[n - 3].matrix == drawn.view && calls[n - 2].kind == Kind::depthRange &&
                    calls[n - 2].zNear == 1.f && calls[n - 2].zFar == 1.f && calls[n - 1].kind == Kind::depthRange &&
                    calls[n - 1].zNear == 0.f && calls[n - 1].zFar == 0.8f && w.driver.callOrder.empty(),
                "OG-286b: drawAll's driver calls in order (depth ranges, PROJECTION, VIEW), taken");
    }
    {
        // OG-391: CustomSkyBoxSceneNode::render 0x2f9591 under the CameraManager camera (stored +0x24 at (4, 5, 6)):
        // setTransform(ETS_WORLD, world) twice, setMaterial(+0x890), drawVertexPrimitiveList(46 vertices, 28
        // triangles), then the driver's flush (vt+0x1d8).
        auto world = *b.skyBoxNode()->absolute;
        world[12] = 4.f;
        world[13] = 5.f;
        world[14] = 6.f;
        const auto flushes = w.driver.dynamicBatch.flushes;
        b.skyBoxRenderNode().render(nullptr);
        auto draws = b.takeVertexDraws();
        bool same = draws.size() == 1 && draws[0].vertices.size() == sky.vertices().size() &&
                    draws[0].indices.size() == sky.indices().size();
        for (std::size_t i = 0; same && i < sky.vertices().size(); ++i)
            same = draws[0].vertices[i].position == sky.vertices()[i].position &&
                   draws[0].vertices[i].color == sky.vertices()[i].color;
        for (std::size_t i = 0; same && i < sky.indices().size(); ++i)
            same = draws[0].indices[i] == sky.indices()[i];
        require(same && draws[0].source == RetailVideoDriverVertexDraw::Source::skyBox && draws[0].world == world &&
                    draws[0].primitiveCount == 28 && draws[0].material.type == sky.material().type &&
                    draws[0].material.textures == sky.material().textures &&
                    w.driver.transforms.calls == std::vector<std::int32_t>{2, 0, 1, 1} &&
                    *w.driver.transforms.matrices[1] == world && w.driver.dynamicBatch.flushes == flushes + 1,
                "OG-391: the sky box's render records its world transforms, its 46-vertex draw and the flush");
        // OG-391: the sun glow's ISceneNode words (CBillboardSceneNode ctor 0x25250d, step 8's layer) and render
        // 0x252759 under the same camera.
        auto &glowNode = b.sunGlowRenderNode();
        const auto &glowAbsolute = *b.sunGlowNode().absolute;
        const auto glowBox = retailBillboardTransformedBox(glowAbsolute, glow.billboard.boundingBox());
        const auto box = glowNode.transformedBoundingBox();
        require(glowNode.automaticCulling() == 1 && glowNode.cameraOffset() == 0.f && glowNode.renderingLayer() == -1 &&
                    glowNode.renderVertexCount(nullptr) == -1 &&
                    glowNode.absoluteTranslation() ==
                        RetailBatchVector{glowAbsolute[12], glowAbsolute[13], glowAbsolute[14]} &&
                    box.minimum == glowBox[0] && box.maximum == glowBox[1],
                "OG-391: the sun glow's EAC_BOX, camera offset 0, layer -1 and getTransformedBoundingBox 0x272b05");
        RetailIrrBillboard expected = glow.billboard;
        RetailIrrBillboard::RenderInput in;
        in.position = {glowAbsolute[12], glowAbsolute[13], glowAbsolute[14]};
        in.cameraPosition = {4.f, 5.f, 6.f};
        in.cameraTarget = {w.camera.node.target[0], w.camera.node.target[1], w.camera.node.target[2]};
        in.cameraUp = {w.camera.node.up[0], w.camera.node.up[1], w.camera.node.up[2]};
        require(expected.render(in).drawn, "OG-391: the reference quad draws");
        glowNode.render(nullptr);
        require(b.takeVertexDraws().empty() && w.driver.transforms.calls.size() == 4,
                "OG-391: CBillboardSceneNode::render 0x252759 with NULL data computes the quad only");
        glowNode.render(reinterpret_cast<void *>(static_cast<std::uintptr_t>(1)));
        draws = b.takeVertexDraws();
        same = draws.size() == 1 && draws[0].vertices.size() == 4 && draws[0].indices.size() == 6;
        for (std::size_t i = 0; same && i < 4; ++i)
            same = draws[0].vertices[i].position == expected.vertices()[i].position &&
                   draws[0].vertices[i].color == expected.vertices()[i].color &&
                   draws[0].vertices[i].texture == expected.vertices()[i].texture;
        for (std::size_t i = 0; same && i < 6; ++i)
            same = draws[0].indices[i] == expected.indices()[i];
        require(same && draws[0].source == RetailVideoDriverVertexDraw::Source::sunGlow &&
                    draws[0].world == retailSceneIdentity && draws[0].primitiveCount == 2 &&
                    draws[0].material.type == 13 && draws[0].material.textures == glow.billboard.material().textures &&
                    w.driver.transforms.calls == std::vector<std::int32_t>{2, 0, 1, 1, 1} &&
                    *w.driver.transforms.matrices[1] == retailSceneIdentity &&
                    w.driver.dynamicBatch.flushes == flushes + 1,
                "OG-391: the glow's render: setTransform(ETS_WORLD, identity), setMaterial(+0x16c), the 4-vertex quad");
        // OG-286b: each vertex draw names its record (index 0 since each take) in the call order.
        const auto calls = b.takeDriverCalls();
        require(calls.size() == 2 && calls[0].kind == RetailVideoDriverCall::Kind::vertexDraw && calls[0].index == 0 &&
                    calls[1].kind == RetailVideoDriverCall::Kind::vertexDraw && calls[1].index == 0,
                "OG-286b: the sky box's and the glow's draws in the driver call order");
    }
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
    // OG-377: BulletTraceManager::render reads the camera's stored +0x24 (getAbsolutePosition): the CameraManager
    // camera, a root child after the manager (load step 5 precedes step 12 in the game; the order does not matter
    // here), at (500, 0, 100).
    require(rejection([&] { b.bulletTraceHost().cameraAbsolutePosition(); }).find("BulletTraceManager::render 0x2f09c5") !=
                std::string::npos,
            "OG-377: getAbsolutePosition of the camera before load step 5 throws");
    w.camera.node.position = {500, 0, 100};
    b.addCameraNode();
    // OG-366: the root walk (updateScene's root OnAnimate) over that list: the hidden trail meshes return
    // (ISceneNode::OnAnimate 0x273340), the hidden impacts return, the manager's OnAnimate 0x2f064d runs, the
    // camera stores its +0x24.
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
    // OG-748 (from the city's trace test): the frame's vertex draw of that record.
    {
        const auto drawn = retailBulletTraceVertexDraw(draws[0]);
        require(drawn.source == RetailVideoDriverVertexDraw::Source::bulletTrace && drawn.primitiveCount == 1 &&
                    drawn.vertices.size() == 3 && drawn.indices.size() == 3 && drawn.world == retailSceneIdentity &&
                    drawn.material.type == 13,
                "OG-748: a trace is one triangle of three vertices");
        for (std::size_t i = 0; i < 3; ++i)
            require(drawn.vertices[i].position == manager.vertices()[i].position &&
                        drawn.vertices[i].color == (i < 2 ? 0xffaaaaaau : 0xff007777u),
                    "OG-748: a trace vertex keeps its place and the ctor's colour");
        const auto &head = drawn.vertices[0].position, &side = drawn.vertices[1].position;
        require(std::abs(std::hypot(side[0] - head[0], side[1] - head[1], side[2] - head[2]) - 3.f) < 0.001f,
                "OG-748: a trace is 3 units wide");
        auto wrong = draws[0];
        wrong.material.setType(0);
        require(!rejection([&] { retailBulletTraceVertexDraw(wrong); }).empty(), "OG-748: a trace of another material type");
        wrong = draws[0];
        wrong.world[12] = 1;
        require(!rejection([&] { retailBulletTraceVertexDraw(wrong); }).empty(), "OG-748: a trace with a world transform");
    }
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
    // drawAll 0x2d87a9 reaches the active camera's OnRegisterSceneNode first. OG-382: the production camera (the
    // CameraManager node) reads getOrientation3D, the driver ctor's 0 before load step 12's setOrientation3D.
    require(w.driver.orientation.orientation3D == 0, "OG-382: getOrientation3D before step 12 is the driver ctor's 0");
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
    // OG-377: with step 12's setOrientation3D(0) the production host's drawAll completes here (no collectAllNodes
    // snapshot yet): the camera's ViewArea and ESNRP_CAMERA entry, its render (PROJECTION, VIEW), the earlier
    // transparent entry through BulletTraceManager::render.
    b.applyOrientation(0, 0);
    scene.drawAll(b.sceneDrawAllHost());
    draws = b.takeBulletTraceDraws();
    require(draws.size() == 1 && scene.transparentList().empty() && scene.cameraList().empty() && b.cameraViewFrustum() &&
                b.cameraViewFrustum()->cameraPosition == RetailVisibilityVector{500.f, 0.f, 100.f} &&
                scene.cameraWorldPosition() == RetailBatchVector{500.f, 0.f, 100.f} && scene.registrationCalls() == 2 &&
                w.driver.transforms.calls == std::vector<std::int32_t>{2, 0} && w.driver.depthRange.calls == 3 &&
                w.options == std::vector<std::pair<std::uint32_t, bool>>{{0x40, false}},
            "OG-377: the production drawAll: camera registration and render, the transparent entry, the driver rows");
    // The earlier registration of the drawAll below, at a (0, 0, 0) +0x230 (distance 0).
    scene.setCameraWorldPosition({0.f, 0.f, 0.f});
    b.bulletManagerOnRegisterSceneNode();
    // OG-366: CCustomSceneManager::OnRegisterSceneNode 0x2d7a59 over the collectAllNodes snapshot of the root's one
    // list: none taken yet (empty); after a collect, the hidden trail meshes return (0x259c3c). OG-390: the impact
    // scenes' nodes run their own vt+0x10 (retailActorOnRegisterSceneNode): each CRootSceneNode ('daer', +0x1d8 == 1)
    // registers nothing, each hidden impact mesh returns at its IsVisible test (0x2a2a26); the walk then reaches the
    // trailing root children: the active camera (CCameraSceneNode::OnRegisterSceneNode 0x256fbd, ESNRP_CAMERA, not a
    // recorded Registration) and the bullet manager (an active trace), its pass-6 entry.
    const auto callsBefore = scene.registrationCalls();
    b.sceneDrawAllHost().registerSceneNodes(scene);
    require(scene.registrationCalls() == callsBefore, "OG-366: the empty snapshot registers nothing");
    w.graph.collectAllNodes();
    std::size_t impactNodes = 0;
    for (const auto *collected : w.graph.collectedNodes())
        impactNodes += !collected->rootChild() && !collected->visible();
    const auto walk = rejection([&] { b.sceneDrawAllHost().registerSceneNodes(scene); });
    const auto &walked = b.registrations();
    require(w.graph.collectedNodes().size() > 5 && w.graph.collectedNodes()[0]->rootChild() && impactNodes >= 8 &&
                walk.empty() && scene.registrationCalls() == callsBefore + 2 && scene.cameraList().size() == 1 &&
                walked.size() == 1 &&
                walked[0].node == RetailWorldSessionBoundary::RenderNode::bulletManager && walked[0].pass == 6 &&
                scene.transparentList().size() == 2,
            "OG-366 / OG-390: OnRegisterSceneNode walks the collected list in order; the hidden impact actor nodes "
            "register nothing through their own vt+0x10, the bullet manager registers: " + walk);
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
    require(draws.size() == 3 && draws[0].vertexCount == 3 && draws[1].vertexCount == 3 && draws[2].vertexCount == 3 &&
                scene.transparentList().empty() && scene.transparentSorted() &&
                scene.currentRenderPass() == RetailSceneRenderPass::none && scene.drawnAttribute() == 0 &&
                scene.cameraWorldPosition() == RetailBatchVector{500.f, 0.f, 100.f} && node.automaticCulling() == 1,
            "drawAll: the drawAll-time registration (distance 260000) sorts before the earlier ones (OG-390: the "
            "snapshot walk's too); all render through BulletTraceManager::render");
    require(host.calls.size() == 4 && host.calls[0] == "depth 0.000000 0.800000" && host.calls[1] == "option 64 0" &&
                host.calls[2] == "depth 1.000000 1.000000" && host.calls[3] == "depth 0.000000 0.800000",
            "drawAll's driver calls: setDepthRange(0, 0.8), setOption(0x40, false), the sky-box depth range");
    bool restarted = false;
    for (int frame = 0; frame < 16 && manager.active(); ++frame)
        b.bulletManagerOnAnimate();
    auto &impact = *b.bulletImpacts()[0];
    require(manager.active() == 0 && impact.root().visible() && impact.root().position() == RetailEffectPoint{0, 1000, 0},
            "OnAnimate at the trace's end shows impact 0 at its target");
    b.bulletManagerOnRegisterSceneNode(); // activeTraces 0: 0x2f036a ble, nothing registers
    // Registrations so far: the first trace, the camera (production drawAll), the earlier entry, the snapshot walk's
    // two (camera and trace; OG-390), the drawAll-time one.
    require(node.automaticCulling() == 1 && scene.transparentList().empty() && scene.registrationCalls() == 6,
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

// OG-535: the session's texture identities (RetailTextureIdentities, the CTextureManager identity owner): the compile
// stream's table first, then the process's texture load order (CResFileManager::updateExternalResources 0x2adb90 / the
// driver's getTexture), NULL for a name that does not open (getTexture 0x2b8766) or decode (0x2b8758), one identity per
// name (findTexture 0x2b852d), a resource built in memory numbered in record order. The names are unique to this check:
// the load order is process-wide.
void textureIdentities() {
    MemoryFiles files;
    for (const char *name : {"og535_c.tga", "og535_early.tga", "og535_late.tga", "og535_driver.tga", "og535_mem.tga",
                             "og535_t0.tga", "og535_t1.tga"})
        files.memory[name] = tga();
    files.memory["og535_bad.tga"] = {1, 2, 3};
    RetailVideoDriverTextures driver(files);
    RetailTextureIdentities ids(files, driver);
    require(!ids.bound() && rejection([&] { ids.texture("og535_c.tga"); }).find("step 4") != std::string::npos,
            "OG-535: an identity before load step 4's compile stream is refused");
    RetailBatchCityStream stream;
    // OG-583: the compile's table holds only names that loaded; a NULL one is in nullTextures (no slot).
    stream.textures = {"og535_c.tga", "og535_c2.tga"};
    stream.nullTextures = {"og583_compiled_missing.tga"};
    ids.bindCompileStream(stream);
    RetailBatchCityStream other;
    require(!rejection([&] { ids.bindCompileStream(other); }).empty(), "OG-535: one compile stream numbers first");
    const auto k = [](std::uint32_t i) { return 0x0A000000u + 0x40u * i; };
    // Loads: early, then a missing and an undecodable image, then late; asked for in the other order.
    for (const char *name : {"og535_early.tga", "og535_missing.tga", "og535_bad.tga", "og535_late.tga"})
        recordCityTextureLoad(name);
    require(ids.texture("og535_late.tga") == k(3) && ids.texture("og535_early.tga") == k(2),
            "OG-535: identities follow the load order, not the order they are asked for");
    require(ids.texture("og535_missing.tga") == 0 && ids.texture("og535_bad.tga") == 0 && ids.texture("") == 0,
            "OG-535: a texture that does not open or decode is NULL and takes no identity");
    require(ids.texture("og535_c.tga") == k(0) && ids.texture("og535_c2.tga") == k(1),
            "OG-535: the compile stream's table keeps its numbering");
    // Its file opens now, and the load order reports it: the compile's getTexture result (NULL) still decides.
    files.memory["og583_compiled_missing.tga"] = tga();
    recordCityTextureLoad("og583_compiled_missing.tga");
    require(ids.texture("og583_compiled_missing.tga") == 0,
            "OG-583: a compile name whose getTexture was NULL stays NULL in the session (no identity)");
    // A driver getTexture loads join the order; the glow's and setTexture stores' words are their names' identities.
    const auto handle = driver.getTexture("./og535_driver.tga");
    require(handle && ids.driverTexture(handle) == k(4) && ids.storedTexture(driver.texture(handle)) == k(4) &&
                ids.driverTexture(0) == 0 && ids.storedTexture(nullptr) == 0,
            "OG-535: a video driver texture's word is its name's session identity");
    const int foreign = 0;
    require(!rejection([&] { ids.driverTexture(handle + 7); }).empty() &&
                !rejection([&] { ids.storedTexture(&foreign); }).empty(),
            "OG-535: a word that is not a driver texture is refused");
    // A name no load reported, and a resource built in memory: numbered when first asked, its table in record order.
    require(ids.texture("og535_mem.tga") == k(5), "OG-535: an unreported name is numbered when first asked for");
    auto source = std::make_shared<RetailActorSceneSource>();
    source->model.images = {"og535_t1.tga", "", "og535_t0.tga", "og535_early.tga"};
    ids.numberImageTable(source);
    ids.numberImageTable(source);
    require(ids.texture("og535_t0.tga") == k(7) && ids.texture("og535_t1.tga") == k(6) &&
                ids.texture("og535_early.tga") == k(2),
            "OG-535: updateExternalResources numbers a resource's image table once, in record order");
    require(!rejection([&] { ids.numberImageTable(nullptr); }).empty(), "OG-535: a NULL resource is refused");
    require(ids.extensionNames() == std::vector<std::string>{"og535_early.tga", "og535_late.tga", "og535_driver.tga",
                                                             "og535_mem.tga", "og535_t1.tga", "og535_t0.tga"},
            "OG-535: the names past the compile table, by identity");
    std::cout << "OG-535 texture identity checks passed\n";
}

// OG-651: a visible Trail's CMeshSceneNode over the production drawAll: OnRegisterSceneNode 0x259c31, the transparent
// list and render 0x25a551's record.
void trailNodes() {
    MemoryFiles files;
    files.memory["trail.tga"] = tga();
    Owners w(files);
    RetailMaterialRendererRegistry renderers;
    retailCreateMaterialRenderers(renderers);
    auto owners = w.owners();
    owners.materialRenderers = &renderers;
    RetailWorldSessionBoundary b(owners);
    RetailTrailManager trails;
    retailLoadGs3dTrailManager(trails);
    for (std::size_t i = 0; i < trails.size(); ++i)
        b.createTrailMesh(trails.trail(i));
    b.addCameraNode();
    b.applyOrientation(0, 0);
    w.camera.node.position = {30, -400, 300};
    auto &scene = b.sceneManager();
    struct Frame {
        std::vector<RetailWorldSessionBoundary::Registration> registered;
        std::vector<RetailVideoDriverVertexDraw> draws;
        std::vector<RetailVideoDriverCall> calls;
    };
    std::uint32_t time = 0;
    const auto frame = [&] {
        trails.update();
        w.graph.animateRoot(++time);
        w.graph.collectAllNodes();
        scene.drawAll(b.sceneDrawAllHost()); // OG-743: each drawAll starts an empty transform list
        Frame f;
        for (const auto &r : b.registrations())
            if (r.node == RetailWorldSessionBoundary::RenderNode::trail)
                f.registered.push_back(r);
        f.draws = b.takeVertexDraws();
        f.calls = b.takeDriverCalls();
        return f;
    };
    const auto matches = [&](const RetailVideoDriverVertexDraw &draw, const RetailTrailMeshNode &node) {
        const auto &trail = *node.trail;
        bool same = draw.source == RetailVideoDriverVertexDraw::Source::trail && draw.world == retailSceneIdentity &&
                    draw.material.type == 25 && draw.material.state.flags == 0x285u &&
                    draw.material.textures == node.material.textures && draw.material.textures[0] != 0 &&
                    draw.vertices.size() == 120 && trail.vertices().size() == 120 &&
                    draw.indices.size() == trail.indexCount() && draw.primitiveCount * 3 == trail.indexCount();
        for (std::size_t i = 0; same && i < draw.vertices.size(); ++i) {
            const auto &a = draw.vertices[i];
            const auto &v = trail.vertices()[i];
            same = a.position == v.position && a.normal == v.normal && a.color == v.color && a.texture == v.uv;
        }
        for (std::size_t i = 0; same && i < draw.indices.size(); ++i)
            same = draw.indices[i] == trail.indices()[i];
        return same;
    };

    auto f = frame();
    require(f.registered.empty() && f.draws.empty(), "OG-651: hidden trail meshes neither register nor draw");

    // Four points along +x on the ground: three segments.
    auto *first = trails.allocTrail();
    first->setColor(0, 0, 0, 192);
    for (int i = 0; i < 4; ++i)
        first->update({40.f * float(i), 0.f, 5.f}, {0.f, 0.f, 1.f}, false);
    f = frame();
    require(f.registered.size() == 1 && f.registered[0].pass == 6 && f.registered[0].data == 0 &&
                !f.registered[0].material && f.registered[0].accepted == 1,
            "OG-651: CMeshSceneNode::OnRegisterSceneNode 0x259c31 registers (this, NULL, NULL, ESNRP_TRANSPARENT) once");
    require(f.draws.size() == 1 && f.draws[0].primitiveCount == 6 && matches(f.draws[0], b.trailMeshes()[0]),
            "OG-651: render 0x25a551 draws the trail's 2N vertices and its used indices with its one SMaterial");
    require(w.driver.transforms.calls == std::vector<std::int32_t>{2, 0, 1, 1} &&
                *w.driver.transforms.matrices[1] == retailSceneIdentity,
            "OG-651: the camera's PROJECTION and VIEW, then setTransform(ETS_WORLD, +0x24) before and after the buffer");
    // setBasicRenderStates 0x2c6661 culls GL_BACK (flag 0x200) with GL's default counterclockwise front: a mark on the
    // ground shows its front to a camera above it.
    for (std::size_t i = 0; i + 2 < f.draws[0].indices.size(); i += 3) {
        const auto &p = f.draws[0].vertices[f.draws[0].indices[i]].position;
        const auto &q = f.draws[0].vertices[f.draws[0].indices[i + 1]].position;
        const auto &r = f.draws[0].vertices[f.draws[0].indices[i + 2]].position;
        require((q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0]) > 0.f,
                "OG-651: every trail triangle is counterclockwise seen from above");
    }
    // The transparent list's position: after the depth range and camera, before drawAll's sky-box range.
    using Kind = RetailVideoDriverCall::Kind;
    require(f.calls.size() == 6 && f.calls[0].kind == Kind::depthRange && f.calls[1].kind == Kind::projection &&
                f.calls[2].kind == Kind::view && f.calls[3].kind == Kind::depthRange &&
                f.calls[4].kind == Kind::depthRange && f.calls[5].kind == Kind::vertexDraw && f.calls[5].index == 0,
            "OG-651: the trail draws in the transparent pass, after the sky box's depth range is put back");

    // EAC_OFF: a camera looking the other way still draws it.
    auto &node = b.trailRenderNode(0);
    require(node.automaticCulling() == 0 && node.cameraOffset() == 0.f && node.renderingLayer() == 0 &&
                node.renderVertexCount(nullptr) == -1 && node.absoluteTranslation() == RetailBatchVector{0.f, 0.f, 0.f},
            "OG-651: the trail node's ISceneNode words");
    const auto target = w.camera.node.target;
    w.camera.node.target = {30, -4000, 300};
    require(frame().draws.size() == 1, "OG-651: a trail behind the camera is not culled (EAC_OFF)");
    w.camera.node.target = target;

    // 0x25a598: outside pass 6 the transparent buffer is skipped; both setTransform calls stay.
    w.driver.transforms.calls.clear();
    node.render(nullptr);
    require(b.takeVertexDraws().empty() && b.takeDriverCalls().empty() &&
                w.driver.transforms.calls == std::vector<std::int32_t>{1, 1},
            "OG-651: a transparent buffer is not drawn outside ESNRP_TRANSPARENT");

    // Every trail of the manager at once, and no fifth.
    for (int k = 1; k < 4; ++k) {
        auto *trail = trails.allocTrail();
        require(trail != nullptr, "OG-651: the manager holds four trails");
        for (int i = 0; i < 2 + k; ++i)
            trail->update({40.f * float(i), 100.f * float(k), 5.f}, {0.f, 0.f, 1.f}, false);
    }
    require(!trails.allocTrail(), "OG-651: a fifth trail is refused");
    f = frame();
    bool all = f.registered.size() == 4 && f.draws.size() == 4;
    for (std::size_t i = 0; all && i < 4; ++i)
        all = std::count_if(f.draws.begin(), f.draws.end(),
                            [&](const auto &draw) { return matches(draw, b.trailMeshes()[i]); }) == 1;
    require(all, "OG-651: four visible trails register and draw once each");

    // Freed, a trail keeps fading: its alpha falls to 0 over the 600 frames, then it hides and leaves the frame.
    trails.freeTrail(first);
    int shown = 0;
    std::uint32_t last = 256;
    bool falling = true;
    while (first->visible() && shown < 700) {
        f = frame();
        for (const auto &draw : f.draws)
            if (matches(draw, b.trailMeshes()[0])) {
                ++shown;
                const auto alpha = draw.vertices[0].color >> 24;
                falling = falling && alpha <= last;
                last = alpha;
            }
    }
    f = frame();
    require(shown == 596 && falling && last == 0 && !first->visible() && f.registered.size() == 3 &&
                f.draws.size() == 3 && std::none_of(f.draws.begin(), f.draws.end(), [&](const auto &draw) {
                    return matches(draw, b.trailMeshes()[0]);
                }),
            "OG-651: the trail fades to nothing and then no longer draws: " + std::to_string(shown) + " frames");

    // Another SMaterial has no pipeline; it stops instead of drawing something else.
    auto other = b.trailMeshes()[0];
    other.material.state.setFlag(512, false);
    require(rejection([&] { retailTrailVertexDraw(other, retailSceneIdentity); }).find("0x25a551") != std::string::npos,
            "OG-651: a TrailMesh SMaterial other than CreateMeshSceneNode's is refused");
    std::cout << "OG-651 trail node checks passed (" << shown << " fading frames)\n";
}

int main(int argc, char **argv) {
    try {
        cameraRegisterOracle();
        storedProjection();
        synthetic();
        trailNodes();
        textureIdentities();
        if (argc >= 3 && std::string(argv[1]) == "--assets")
            retail(argv[2]);
        std::cout << "World host boundary checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
