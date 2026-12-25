// OG-680: the cameras of the script scenes, played by the CameraManager of the session.
//
// 1. The CamSets (opcode 12, Script::executeCommand 0x33b5a4: setSceneCamera(findObject(name)), enterMode(3, 0,
//    argument2 / 1000.0f)) of every script are taken from the Script VM decoder (PlayScript children included): which
//    SceneCamera, in which order, with which transition. The SceneCamera's position and look-at words are read here from
//    the retail level records (SceneCamera::Load 0x334fe9); tests/world_session.cpp compares the session's SceneCameras
//    with the same words, and tests/retail_script_vm_cameras.cpp runs the commands through RetailScriptVm.
// 2. RetailCameraManager runs over every scene: each frame's eye and look-at must be the straight line between the two
//    script cameras at the transition's progress, then the script camera. A camera that comes before the end of the
//    transition starts at the previous script camera.
// 3. Every one of those frames is tested against the static city: no triangle may cut the pyramid from the eye to the
//    near plane, and a scene whose eye does not see its look-at point is reported. The script cameras for which the retail
//    data does that itself are pinned below.
//
// The camera while the Player leaves a car is checked in tests/world_session.cpp (retailStealOccupiedCar).
//
// --trace <file>...: the near-plane test of part 3 over the frames of an OPENGANGSTAR_OG680_TRACE log (see CAMERA.md).
#include "filesystem.h"
#include "game_assets.h"
#include "retail_batch_grid.h"
#include "retail_camera.h"
#include "retail_script_vm.h"
#include "retail_visibility.h"
#include "scene_camera_records.h"
#include "script_program.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <deque>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Vec = std::array<float, 3>;
void require(bool value, const std::string& message)
{
    if (!value) throw std::runtime_error(message);
}
Vec add(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec sub(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec mul(const Vec& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec cross(const Vec& a, const Vec& b)
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
Vec unit(const Vec& a) { return mul(a, 1 / std::sqrt(dot(a, a))); }
float distance(const Vec& a, const Vec& b) { return std::sqrt(dot(sub(a, b), sub(a, b))); }

// The static city's triangles in a 1000 cm grid.
class Walls {
public:
    // The meshes that the static batches are compiled from, at their stored absolute matrices.
    explicit Walls(const CityAssets& city)
    {
        const auto world = retailVisibilityCityWorld(city);
        for (const auto node : retailBatchCityStream(city, world, 480).registeredNodes) {
            const auto& binding = world.meshBindings.at(node);
            const auto& m = binding.absolute;
            for (const auto& buffer : binding.mesh->buffers)
                for (size_t i = 0; i + 2 < buffer.indices.size(); i += 3) {
                    std::array<Vec, 3> t{};
                    for (size_t k = 0; k < 3; ++k) {
                        const auto& p = binding.mesh->positions.at(buffer.indices[i + k]);
                        for (size_t axis = 0; axis < 3; ++axis)
                            t[k][axis] = p[0] * m[axis] + p[1] * m[4 + axis] + p[2] * m[8 + axis] + m[12 + axis];
                    }
                    const auto id = triangles.size();
                    triangles.push_back(t);
                    const auto lo = cell(std::min({t[0][0], t[1][0], t[2][0]}), std::min({t[0][1], t[1][1], t[2][1]}));
                    const auto hi = cell(std::max({t[0][0], t[1][0], t[2][0]}), std::max({t[0][1], t[1][1], t[2][1]}));
                    for (int x = lo.first; x <= hi.first; ++x)
                        for (int y = lo.second; y <= hi.second; ++y) cells[{x, y}].push_back(id);
                }
        }
        require(triangles.size() > 10000, "the static city has too few triangles");
    }
    size_t count() const { return triangles.size(); }
    // The first triangle on the segment a-b as a fraction of its length.
    std::optional<float> hit(const Vec& a, const Vec& b) const
    {
        std::optional<float> best;
        for (const auto id : near(a, b)) {
            const auto t = cut(triangles[id], a, b);
            if (t && (!best || *t < *best)) best = t;
        }
        return best;
    }
    // Whether a triangle meets the pyramid from the eye to the near plane's rectangle: one of its edges crosses a face of
    // the pyramid, or an edge of the pyramid crosses the triangle.
    bool cutsNearPlane(const Vec& eye, const Vec& target, float fov, float nearPlane, float aspect) const
    {
        const auto forward = unit(sub(target, eye));
        const auto right = unit(cross(forward, {0, 0, 1}));
        const auto up = cross(right, forward);
        const float y = nearPlane * std::tan(fov * 0.5f), x = y * aspect;
        const auto centre = add(eye, mul(forward, nearPlane));
        std::array<Vec, 4> c{};
        for (size_t i = 0; i < 4; ++i)
            c[i] = add(centre, add(mul(right, i == 0 || i == 3 ? -x : x), mul(up, i < 2 ? -y : y)));
        std::vector<std::array<Vec, 3>> faces{{c[0], c[1], c[2]}, {c[0], c[2], c[3]}};
        for (size_t i = 0; i < 4; ++i) faces.push_back({eye, c[i], c[(i + 1) % 4]});
        const Vec reach{x + y + nearPlane, x + y + nearPlane, 0};
        for (const auto id : near(sub(eye, reach), add(eye, reach))) {
            const auto& t = triangles[id];
            for (size_t i = 0; i < 4; ++i)
                if (cut(t, eye, c[i]) || cut(t, c[i], c[(i + 1) % 4])) return true;
            for (size_t i = 0; i < 3; ++i)
                for (const auto& face : faces)
                    if (cut(face, t[i], t[(i + 1) % 3])) return true;
        }
        return false;
    }

private:
    std::vector<std::array<Vec, 3>> triangles;
    std::map<std::pair<int, int>, std::vector<size_t>> cells;
    static std::pair<int, int> cell(float x, float y)
    {
        return {int(std::floor(x / 1000.f)), int(std::floor(y / 1000.f))};
    }
    std::set<size_t> near(const Vec& a, const Vec& b) const
    {
        std::set<size_t> ids;
        const auto lo = cell(std::min(a[0], b[0]), std::min(a[1], b[1])), hi = cell(std::max(a[0], b[0]), std::max(a[1], b[1]));
        for (int x = lo.first; x <= hi.first; ++x)
            for (int y = lo.second; y <= hi.second; ++y)
                if (const auto found = cells.find({x, y}); found != cells.end())
                    ids.insert(found->second.begin(), found->second.end());
        return ids;
    }
    static std::optional<float> cut(const std::array<Vec, 3>& t, const Vec& a, const Vec& b)
    {
        const auto e1 = sub(t[1], t[0]), e2 = sub(t[2], t[0]), d = sub(b, a), p = cross(d, e2);
        const float det = dot(e1, p);
        if (std::abs(det) < 1e-6f) return std::nullopt;
        const auto s = sub(a, t[0]);
        const float u = dot(s, p) / det;
        if (u < 0 || u > 1) return std::nullopt;
        const auto q = cross(s, e1);
        const float v = dot(d, q) / det, w = dot(e2, q) / det;
        if (v < 0 || u + v > 1 || w < 0 || w > 1) return std::nullopt;
        return w;
    }
};

constexpr float screenAspect = 569.f / 320.f; // OG-508: the device screen

struct ScriptCamera {
    size_t script, command;
    bool follow;
    std::string name;
    int32_t transitionMs;
};
void flatten(const std::vector<std::vector<RetailScriptCommand>>& scripts, size_t script, size_t first, size_t depth,
             std::vector<ScriptCamera>& out)
{
    require(depth < 8, "PlayScript recursion");
    for (size_t i = first; i < scripts.at(script).size(); ++i) {
        const auto& command = scripts[script][i];
        if (command.opcode == 1) flatten(scripts, size_t(command.number(1)), 0, depth + 1, out);
        if (command.opcode == 12) out.push_back({script, i, false, command.text(1), command.number(2)});
        if (command.opcode == 13) out.push_back({script, i, true, {}, command.number(1)});
    }
}

// Mode 3 reads no object, no height and no input.
class SceneCameraHost final : public RetailCameraHost {
public:
    size_t listeners = 0;
    RetailCameraVector position(RetailCameraObject) override { none(); }
    RetailCameraVector front(RetailCameraObject) override { none(); }
    RetailCameraVector right(RetailCameraObject) override { none(); }
    bool hasSceneNode(RetailCameraObject) override { none(); }
    RetailCameraVector sceneNodeZAxis(RetailCameraObject) override { none(); }
    float heightAboveGround(RetailCameraObject) override { none(); }
    RetailCameraVector cameraOffset(RetailCameraObject) override { none(); }
    void setCameraOffset(RetailCameraObject, const RetailCameraVector&) override { none(); }
    float followPhysicsHeight(RetailCameraObject, const RetailCameraVector&) override { none(); }
    RetailCameraObject playerTarget(RetailCameraObject) override { none(); }
    int32_t velocityDirection(RetailCameraObject) override { none(); }
    float speed(RetailCameraObject) override { none(); }
    RetailCameraVector basisX(RetailCameraObject) override { none(); }
    RetailCameraVector basisY(RetailCameraObject) override { none(); }
    RetailCameraVehicleSettings vehicleSettings(RetailCameraObject) override { none(); }
    void vehicleCameraEnter(RetailCameraObject) override { none(); }
    void fpsEnter(RetailCameraObject) override { none(); }
    void fpsExit(RetailCameraObject) override { none(); }
    bool menuConsumedCursors() override { none(); }
    std::vector<RetailCameraTouchPoint> touchPoints() override { none(); }
    void rotatePlayer(float) override { none(); }
    void setListener(const RetailCameraVector&, const RetailCameraVector&, const RetailCameraVector&) override { ++listeners; }
    int32_t lrand48() override { none(); }
    float cameraShakeTimer() override { none(); }
    void setCameraShakeTimer(float) override { none(); }

private:
    [[noreturn]] static void none() { throw std::logic_error("a script camera reads an owner that mode 3 does not have"); }
};

int trace(const Walls& walls, int count, char** files)
{
    for (int i = 0; i < count; ++i) {
        std::ifstream in(files[i]);
        require(bool(in), std::string("cannot read ") + files[i]);
        size_t frames = 0, cuts = 0, hidden = 0;
        std::string line, spans, previousKind;
        long first = -1, last = -1;
        const auto flush = [&] {
            if (first >= 0) spans += " " + std::to_string(first) + "-" + std::to_string(last) + "(" + previousKind + ")";
            first = -1;
        };
        while (std::getline(in, line)) {
            std::istringstream row(line);
            long frame = 0;
            int mode = 0, kind = 0;
            Vec eye{}, target{};
            float fov = 0, nearPlane = 0;
            row >> frame >> mode >> kind;
            for (auto& v : eye) row >> v;
            for (auto& v : target) row >> v;
            row >> fov >> nearPlane;
            require(bool(row), "bad trace line: " + line);
            ++frames;
            const bool inside = walls.cutsNearPlane(eye, target, fov, nearPlane, screenAspect);
            const auto wall = walls.hit(eye, target);
            const bool behind = wall && *wall < 0.95f;
            cuts += inside;
            hidden += behind;
            if (!inside && !behind) continue;
            const auto label = std::string(inside ? "inside" : "behind") + " mode " + std::to_string(mode);
            if (first < 0 || frame != last + 1 || label != previousKind) flush(), first = frame, previousKind = label;
            last = frame;
        }
        flush();
        std::cout << files[i] << ": " << frames << " frames, near plane in the static city in " << cuts << ", look-at point hidden by it in " << hidden
                  << ":" << spans << '\n';
    }
    return 0;
}

// The script cameras between two CamDefaults (opcode 13) of a script with its children.
struct Scene {
    std::string name;
    std::vector<ScriptCamera> cameras;
};
std::vector<Scene> scriptScenes(const std::vector<std::vector<RetailScriptCommand>>& scripts)
{
    std::set<size_t> children;
    for (const auto& script : scripts)
        for (const auto& command : script)
            if (command.opcode == 1) children.insert(size_t(command.number(1)));
    std::vector<Scene> scenes;
    std::set<std::pair<size_t, size_t>> covered;
    const auto add = [&](size_t script) {
        std::vector<ScriptCamera> commands;
        flatten(scripts, script, 0, 0, commands);
        Scene scene;
        const auto finish = [&] {
            if (!scene.cameras.empty()) scenes.push_back(std::move(scene));
            scene = {};
        };
        for (const auto& command : commands) {
            if (command.follow) {
                finish();
                continue;
            }
            if (scene.cameras.empty())
                scene.name = "script " + std::to_string(script) + " from " + std::to_string(command.script) + ":" +
                             std::to_string(command.command);
            scene.cameras.push_back(command);
            covered.insert({command.script, command.command});
        }
        finish();
    };
    for (size_t script = 0; script < scripts.size(); ++script)
        if (!children.count(script)) add(script);
    size_t camSets = 0;
    for (size_t script = 0; script < scripts.size(); ++script)
        for (size_t i = 0; i < scripts[script].size(); ++i)
            if (scripts[script][i].opcode == 12) {
                ++camSets;
                require(covered.count({script, i}) == 1, "CamSet of no scene: script " + std::to_string(script) + " command " +
                                                             std::to_string(i) + ' ' + scripts[script][i].text(1));
            }
    std::cout << camSets << " CamSets in " << scripts.size() << " scripts, " << scenes.size() << " scenes\n";
    return scenes;
}

void testScenes(const CityAssets& city, const Walls& walls, const std::vector<std::vector<RetailScriptCommand>>& scripts)
{
    const auto records = sceneCameraRecords(city);
    size_t shots = 0, frames = 0;
    std::map<std::string, size_t> cuts, blocked;
    const auto vec = [](const std::array<int32_t, 3>& words) { return Vec{float(words[0]), float(words[1]), float(words[2])}; };
    for (const auto& scene : scriptScenes(scripts)) {
        // `share`: the part of each transition that runs before the next CamSet. The whole one also holds the camera for
        // 100 ms and looks for walls; the half one checks where the next transition starts.
        for (const double share : {1., .5}) {
            const bool whole = share == 1;
            SceneCameraHost host;
            RetailCameraManager manager;
            manager.node.setFarValue(9000.0f); // GS3DStuff::load step 5 (literal 0x2e01b8)
            for (size_t shot = 0; shot < scene.cameras.size(); ++shot) {
                const auto& command = scene.cameras[shot];
                const auto found = records.find(command.name);
                require(found != records.end(), scene.name + ": no SceneCamera " + command.name);
                const auto camera = RetailSceneCamera::load(vec(found->second.eye), found->second.target);
                require(camera.position == vec(found->second.eye) && camera.lookAt == vec(found->second.target),
                        command.name + ": SceneCamera::Load does not keep the record's words");
                // enterMode's `from` is the current camera's: the previous script camera, whatever the transition reached.
                Vec fromEye = manager.position(), fromTarget = manager.lookAt();
                if (shot) {
                    const auto& previous = records.at(scene.cameras[shot - 1].name);
                    require(fromEye == vec(previous.eye) && fromTarget == vec(previous.target),
                            scene.name + ": " + command.name + " does not start at the previous script camera");
                }
                manager.setSceneCamera(camera);
                manager.enterMode(host, 3, retailCameraNull, command.transitionMs / 1000.0f, 0);
                const double transition = std::max(command.transitionMs, 0);
                const double end = whole ? transition + 100. : transition * share;
                constexpr double step = 20;
                for (double ms = 0; ms < end; ms += step) {
                    manager.update(host, float(step));
                    ++frames;
                    const float part = transition > 0 ? float(std::min(1., (ms + step) / transition)) : 1.f;
                    const auto eye = add(fromEye, mul(sub(camera.position, fromEye), part));
                    const auto target = add(fromTarget, mul(sub(camera.lookAt, fromTarget), part));
                    const auto& node = manager.node;
                    require(manager.mode == 3 && distance(node.position, eye) < 1 && distance(node.target, target) < 1,
                            scene.name + ": " + command.name + " off the script's line at " + std::to_string(ms) + " ms by " +
                                std::to_string(distance(node.position, eye)) + " / " +
                                std::to_string(distance(node.target, target)) + " cm");
                    // CameraManager's own projection: SceneCamera::Load 0x334fe9 leaves the record's FOV, near and far unread.
                    require(std::abs(node.fov - 0.872665f) < 1e-5f && node.nearValue == 50.f && node.farValue == 9000.f,
                            scene.name + ": the projection is not 50 degrees, 50 to 9000 cm");
                    // The way to a scene's first camera starts at the follow camera, which is not here.
                    if (!whole || (!shot && part < 1)) continue;
                    if (walls.cutsNearPlane(node.position, node.target, node.fov, node.nearValue, screenAspect))
                        ++cuts[command.name];
                    if (const auto wall = walls.hit(node.position, node.target); wall && *wall < 0.95f) ++blocked[command.name];
                }
                shots += whole;
            }
            require(!whole || host.listeners > 0, scene.name + ": the finished camera never moved the sound listener");
        }
    }
    std::cout << shots << " script cameras played, " << frames << " frames, " << walls.count() << " triangles\n";
    // Frames in which the original's own camera (its SceneCamera records on its own line) has the static city inside the
    // near plane's pyramid. Everything else must be clear.
    const std::set<std::string> originalCuts{
        "SceneCamera_C2M703", "SceneCamera_C2M704", "SceneCamera_C3M11_01B", "SceneCamera_C3M11_01D",
        "SceneCamera_C3M11_07A", "SceneCamera_C3M11_07B", "SceneCamera_C3M11_08A", "SceneCamera_C3M11_08B",
        "SceneCamera_C3M2_10", "SceneCamera_C3M4_06B", "SceneCamera_C3M5_03A", "SceneCamera_C3M5_03B",
        "SceneCamera_C3M6_04C", "SceneCamera_C3M8_13B", "SceneCamera_C3M8_14", "SceneCamera_C4M5_G1B",
        "SceneCamera_C4M6_05B", "SceneCamera_C5M0_05", "SceneCamera_C5M2_04", "SceneCamera_C5M3_08B",
        "SceneCamera_C6M3_M_04B", "SceneCamera_C6M3_M_10", "SceneCamera_C6M3_Y_18", "SceneCamera_C6M4_M_02B",
        "SceneCamera_C6M4_Y_08A", "SceneCamera_C6M4_Y_08B", "SceneCamera_C6M5_M_05B", "SceneCamera_C6M6_M_02",
        "SceneCamera_C6M6_M_10", "SceneCamera_C6M6_Y_06", "SceneCamera_C6M7_Y_17B", "SceneCamera_C7M5_06",
        "SceneCamera_c2m601", "SceneCamera_c2m604", "SceneCamera_c7m1_03", "SceneCamera_c7m4_01",
        "SceneCamera_c7m4_02", "SceneCamera_zomb02"};
    std::set<std::string> found;
    std::string names;
    for (const auto& [name, n] : cuts) {
        std::cout << "near plane in the static city: " << name << " " << n << " frames\n";
        found.insert(name);
        names += " " + name;
    }
    for (const auto& [name, n] : blocked) std::cout << "look-at point hidden by the static city: " << name << " " << n << " frames\n";
    require(found == originalCuts, "the scene cameras inside the static city changed:" + names);
}
} // namespace

int main(int argc, char** argv)
{
    try {
        require(argc >= 3 && std::string(argv[1]) == "--assets", "usage: cinematic_cameras_test --assets <root> [--trace <file>...]");
        ResourceFileSystem files(argv[2]);
        const auto city = loadCityAssets(files);
        const Walls walls(city);
        if (argc > 4 && std::string(argv[3]) == "--trace") return trace(walls, argc - 4, argv + 4);
        testScenes(city, walls, decodeRetailScriptProgram(loadCityScriptProgram(files)));
        std::cout << "cinematic_cameras_test passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "cinematic_cameras_test failed: " << error.what() << '\n';
        return 1;
    }
}
