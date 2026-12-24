// OG-680: the cameras of every script scene in CityRender, and the camera while the player leaves a car.
//
// 1. Every CamSet (opcode 12, Script::executeCommand 0x33b5a4: setSceneCamera(findObject(name)), enterMode(3, 0,
//    argument2 / 1000.0f)) of a CityRender scene is compared with the script decoded independently by the Script VM decoder
//    (PlayScript children included): which SceneCamera, in which order, with which transition. The SceneCamera's position
//    and look-at words are read here from the retail level records (SceneCamera::Load 0x334fe9), not from city_assets.
// 2. The production timeline (CityCameraTimeline and CameraManager) runs over every scene: each frame's eye and look-at
//    must be the straight line between the two script cameras at the transition's progress, then the script camera.
// 3. Every one of those frames is tested against the static city: no triangle may cut the pyramid from the eye to the
//    near plane, and a scene whose eye does not see its look-at point is reported. The script cameras for which the retail
//    data does that itself are pinned below.
// 4. PlayerTest::stopDriving puts the player in the seat before the follow camera is entered.
//
// --trace <file>...: the near-plane test of part 3 over the frames of an OPENGANGSTAR_OG680_TRACE log (see CAMERA.md).
#include "city_assets.h"
#include "city_view.h"
#include "filesystem.h"
#include "retail_character.h"
#include "retail_random48.h"
#include "retail_script_vm.h"
#include "retail_vehicle.h"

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
    explicit Walls(const CityDrawData& draw)
    {
        for (size_t s = 0; s < draw.districtSurfaceCount; ++s) {
            const auto& surface = draw.surfaces[s];
            for (size_t i = surface.firstIndex; i + 2 < size_t(surface.firstIndex) + surface.indexCount; i += 3) {
                std::array<Vec, 3> t{};
                for (size_t k = 0; k < 3; ++k) t[k] = draw.vertices[draw.indices[i + k]].position;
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

struct Named {
    std::string name;
    const std::vector<CityCameraMove>* cameras = nullptr;
    std::optional<uint32_t> followMs;
    uint32_t followTransitionMs = 0;
    std::optional<CityMissionCinematic::ScriptEntrance> entrance;
};

using Route = CityPostFightScene::MissionCheckpoint;
std::vector<Named> routeScenes(const Route& route)
{
#define SCENE(member) {#member, &Route::member}
    static const std::vector<std::pair<const char*, const CityMissionCinematic Route::*>> scenes = {
        SCENE(cinematic), SCENE(pierCinematic), SCENE(weaponShopCinematic), SCENE(lcClosingCinematic), SCENE(postLcIntro),
        SCENE(postLcAmbush), SCENE(postLcTail), SCENE(postLcConfrontation), SCENE(postLcPhone), SCENE(postLcFightIntro),
        SCENE(locoNextIntro), SCENE(locoCooperIntro), SCENE(cooperNextIntro), SCENE(cooperNextArrival),
        SCENE(cooperNextClosing), SCENE(brawlNextIntro), SCENE(basketballArrival), SCENE(basketballClosing),
        SCENE(postBasketballIntro), SCENE(postBasketballAmbush), SCENE(postBasketballBriefing), SCENE(repairArrival),
        SCENE(deliveryClosing), SCENE(elToroIntro), SCENE(elToroArrival), SCENE(elToroInterlude), SCENE(elToroDeparture),
        SCENE(elToroClosing), SCENE(vanMissionIntro), SCENE(vanBriefing), SCENE(vanArrival), SCENE(vanReentryBriefing),
        SCENE(vanSecondArrival), SCENE(vanProtectionApproach), SCENE(vanHandshake), SCENE(vanHandshakeBriefing),
        SCENE(vanThirdArrival), SCENE(vanPoliceReveal), SCENE(vanEscapeDebrief), SCENE(vanFourthArrival), SCENE(vanClosing),
        SCENE(script19Intro), SCENE(script19Arrival), SCENE(script19Interlude), SCENE(script19SecondDebrief),
        SCENE(script19Closing), SCENE(script20Intro), SCENE(script20Arrival), SCENE(script20Interlude), SCENE(script20Retreat),
        SCENE(script20Closing), SCENE(script32Intro), SCENE(script33Intro), SCENE(script33RaceIntro), SCENE(script33Closing),
        SCENE(script36Intro), SCENE(script36Arrival), SCENE(script36Debrief), SCENE(script36Reinforcements),
        SCENE(script36Closing)};
#undef SCENE
    std::vector<Named> out;
    for (const auto& [name, member] : scenes) {
        const auto& s = route.*member;
        out.push_back({name, &s.cameras, s.followCameraMs, s.followCameraTransitionMs, s.entrance});
    }
    return out;
}

// SceneCamera records (type 7) of the retail level data: name -> position and look-at words.
struct SceneCameraWords {
    std::array<int32_t, 3> eye{}, target{};
};
std::map<std::string, SceneCameraWords> sceneCameraRecords(const CityAssets& city)
{
    std::map<std::string, SceneCameraWords> out;
    for (const auto& district : city.districts) {
        const auto& bytes = district.objects;
        size_t at = 0;
        const auto word = [&](size_t offset) {
            require(offset + 4 <= bytes.size(), "SceneCamera record past the level data's end");
            uint32_t bits = 0; // big-endian words
            for (size_t i = 0; i < 4; ++i) bits = bits << 8 | uint8_t(bytes[offset + i]);
            int32_t value = 0;
            std::memcpy(&value, &bits, 4);
            return value;
        };
        const auto count = word(at);
        at += 4;
        for (int32_t i = 0; i < count; ++i) {
            const auto size = size_t(word(at));
            size_t p = at + 4;
            at = p + size;
            if (word(p) != 7) continue;
            p += 4;
            const auto text = [&] {
                const auto length = size_t(word(p));
                require(p + 4 + length <= bytes.size(), "SceneCamera string past the level data's end");
                std::string value(reinterpret_cast<const char*>(bytes.data()) + p + 4, length);
                while (!value.empty() && value.back() == '\0') value.pop_back();
                p += 4 + length;
                return value;
            };
            const auto name = text();
            p += 16;
            text();
            text();
            p += 4;
            SceneCameraWords camera;
            for (auto& v : camera.eye) v = word(p), p += 4;
            p += 25 + 12; // rotation, scale, boolean; far, FOV and near, which SceneCamera::Load does not use
            for (auto& v : camera.target) v = word(p), p += 4;
            out.emplace(name, camera);
        }
    }
    return out;
}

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

// PlayerTest::stopDriving 0x304701 -> updateCarInteraction case 6 -> enterMode(0, player, 0.3): FollowCamera::init reads the
// seat, not the place where the player got in.
void testCarExit(const CityOpening& opening, const CityTerrain& terrain)
{
    require(opening.vehicleActor && opening.vehicleCharacterClips, "the opening has no player car");
    const Vec carAt{-57925, -27621, 771.57f}, boarded{-52617.9f, -20761, 753.5f};
    const auto& actor = opening.actors.at(*opening.vehicleActor);
    for (const size_t side : {size_t(0), size_t(1)}) {
        CityPlayback playback;
        playback.player = CityPlayerPose{boarded, 90};
        playback.vehicle = CityVehiclePose{carAt, 90};
        playback.vehicle->occupied = true;
        playback.vehicle->buttonExitSide = side;
        CityCameraWorld camera;
        RetailRandom48 random;
        camera.random = &random;
        const CityCameraScene scene{opening, terrain, playback};
        cityCameraLoad(camera, scene, false);
        cityCameraEnterMode(camera, scene, 2, CityCameraWorld::vehicle, 0, 0);
        cityCameraUpdate(camera, scene, 16);
        cityCameraUpdate(camera, scene, 16);
        const auto driving = camera.manager.node.position;
        require(distance(driving, carAt) < 1500, "the vehicle camera is not at the car");
        cityCameraEnterMode(camera, scene, 0, CityCameraWorld::player, 0.3f, 0);
        // Vehicle GetRight / GetFront at 90 degrees, and the door dummy in the car's model.
        const auto name = std::string(retailVehicleDoorNodeUid(side == 0));
        const auto node = std::find_if(actor.model.nodes.begin(), actor.model.nodes.end(),
                                       [&](const CityNode& n) { return n.name == name; });
        require(node != actor.model.nodes.end(), "the car has no " + name);
        const Vec local = node->translation; // the dummy hangs on the car's root
        const Vec door{carAt[0] - local[1], carAt[1] + local[0], carAt[2]};
        const auto end = camera.manager.targetTransition.end;
        Vec best{};
        float error = 1e9f;
        for (const bool low : {false, true}) { // isLowVehicle: 111 / 11 or 118 / 21
            const auto seat = retailCharacterSeatPosition(side == 0, low, door, {0, -1, 0}, {1, 0, 0});
            const float d = std::hypot(end[0] - seat[0], end[1] - seat[1]);
            if (d < error) error = d, best = seat;
        }
        std::cout << "exit side " << side << ": follow target (" << end[0] << ", " << end[1] << ", " << end[2]
                  << "), original seat (" << best[0] << ", " << best[1] << "), " << error << " cm apart\n";
        require(error < 1, "the exit's follow camera does not look at the seat");
        for (int frame = 0; frame < 25; ++frame) {
            if (frame == 1) { // CityPlayback::drive starts the exit in the same frame, after the camera calls
                playback.player = CityPlayerPose{{carAt[0], carAt[1] + (side ? -210.f : 210.f), carAt[2]}, 90};
                playback.vehicle->occupied = false;
                playback.vehicle->doorAction = CityVehiclePose::DoorAction{side, true, 0};
            }
            const auto before = camera.manager.node.target;
            cityCameraUpdate(camera, scene, 16);
            require(distance(camera.manager.node.position, carAt) < 1500, "the exit camera leaves the car");
            if (frame > 1)
                require(distance(camera.manager.node.target, before) < 60, "the exit camera jumps in frame " + std::to_string(frame));
            if (playback.vehicle->doorAction) playback.vehicle->doorAction->elapsedMs += 16;
        }
        // At the clip's end the camera has followed the clip's root motion out of the seat (the player's scene yaw is the
        // car's minus 90 degrees, 0 here).
        const auto& clip = (*opening.vehicleCharacterClips)[side].exit;
        const auto root = std::find_if(clip.channels.begin(), clip.channels.end(), [](const CityAnimationChannel& c) {
            return c.transform == CityAnimationTransform::translation && c.target == "Bip01-node";
        });
        require(root != clip.channels.end(), "the exit clip has no root track");
        playback.vehicle->doorAction->elapsedMs = clip.durationMs;
        cityCameraUpdate(camera, scene, 16);
        const auto& out = camera.manager.node.target;
        const auto key = [&](double ms) { // the last key at or before the time; the clip starts and ends on keys
            const auto next = std::find_if(root->keys.begin(), root->keys.end(),
                                           [&](const CityAnimationKey& k) { return k.timeMs > ms; });
            require(next != root->keys.begin(), "the exit clip starts before its root track");
            return std::prev(next)->value;
        };
        const auto first = key(root->clipStartMs), last = key(double(root->clipStartMs) + clip.durationMs);
        const Vec moved{last[0] - first[0], last[1] - first[1], 0};
        std::cout << "exit clip root motion (" << moved[0] << ", " << moved[1] << "), camera moved (" << out[0] - end[0] << ", "
                  << out[1] - end[1] << ")\n";
        require(std::hypot(moved[0], moved[1]) > 50 && std::hypot(out[0] - end[0] - moved[0], out[1] - end[1] - moved[1]) < 1,
                "the exit camera does not follow the clip's root motion");
    }
}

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

void testScenes(const CityOpening& opening, const CityAssets& city, const CityTerrain& terrain, const Walls& walls,
                const std::vector<std::vector<RetailScriptCommand>>& scripts)
{
    const auto records = sceneCameraRecords(city);
    for (const auto& [name, shot] : opening.namedCameras) {
        const auto found = records.find(name);
        require(found != records.end(), "no SceneCamera record " + name);
        for (size_t i = 0; i < 3; ++i)
            require(shot.eye[i] == float(found->second.eye[i]) && shot.target[i] == float(found->second.target[i]),
                    name + ": position or look-at differs from its level record");
    }

    const auto& route = *opening.payphone->postFight.nextCheckpoint;
    size_t shots = 0, frames = 0, follows = 0;
    std::map<std::string, size_t> cuts, blocked;
    std::set<std::pair<size_t, size_t>> consumed;
    std::set<size_t> routeScripts;
    auto scenes = routeScenes(route);
    const auto routeCount = scenes.size();
    // The opening, the payphone call and the scene after its fight have no derived entrance. Their CamSets are found in the
    // scripts instead: the longest run from the next camera on, until every camera has its command (the opening plays the
    // loading scene's script and then script 17).
    std::deque<std::vector<CityCameraMove>> parts;
    const auto locate = [&](const std::string& name, const std::vector<CityCameraMove>& cameras) {
        require(!cameras.empty(), name + ": no cameras");
        for (size_t from = 0; from < cameras.size();) {
            size_t longest = 0;
            CityMissionCinematic::ScriptEntrance entrance{};
            for (size_t script = 0; script < scripts.size(); ++script)
                for (size_t first = 0; first < scripts[script].size(); ++first) {
                    if (scripts[script][first].opcode != 12) continue;
                    std::vector<ScriptCamera> commands;
                    flatten(scripts, script, first, 0, commands);
                    size_t matched = 0;
                    for (const auto& command : commands) {
                        if (command.follow) continue;
                        if (from + matched == cameras.size()) break;
                        const auto record = records.find(command.name);
                        const auto& move = cameras[from + matched];
                        bool same = record != records.end() && move.durationMs == uint32_t(std::max(command.transitionMs, 0));
                        for (size_t axis = 0; same && axis < 3; ++axis)
                            same = move.second.eye[axis] == float(record->second.eye[axis]) &&
                                   move.second.target[axis] == float(record->second.target[axis]);
                        if (!same) break;
                        ++matched;
                    }
                    if (matched <= longest) continue;
                    longest = matched;
                    entrance.script = uint32_t(script);
                    entrance.firstCommand = uint32_t(first);
                }
            require(longest > 0, name + ": camera " + std::to_string(from) + " is in no script");
            parts.emplace_back(cameras.begin() + std::ptrdiff_t(from), cameras.begin() + std::ptrdiff_t(from + longest));
            scenes.push_back({name + " " + std::to_string(from), &parts.back(), {}, 0, entrance});
            from += longest;
        }
    };
    locate("opening", opening.cameras);
    locate("payphone call", opening.payphone->cinematicCameras);
    locate("after the payphone fight", opening.payphone->postFight.cameras);
    for (const auto& scene : scenes) {
        if (!scene.entrance) {
            require(scene.cameras->empty(), scene.name + ": cameras without a script entrance");
            continue;
        }
        routeScripts.insert(scene.entrance->script);
        std::vector<ScriptCamera> commands;
        flatten(scripts, scene.entrance->script, scene.entrance->firstCommand, 0, commands);
        size_t at = 0;
        std::vector<Vec> eyes;
        std::string report;
        std::optional<int32_t> defaulted;
        std::vector<std::string> names;
        for (const auto& move : *scene.cameras) {
            while (at < commands.size() && commands[at].follow) defaulted = commands[at++].transitionMs;
            require(at < commands.size(), scene.name + ": more cameras than its script has CamSets");
            const auto& command = commands[at++];
            const auto found = records.find(command.name);
            require(found != records.end(), scene.name + ": no SceneCamera " + command.name);
            for (size_t i = 0; i < 3; ++i)
                require(move.second.eye[i] == float(found->second.eye[i]) && move.second.target[i] == float(found->second.target[i]),
                        scene.name + ": the CamSet at script " + std::to_string(command.script) + " command " +
                            std::to_string(command.command) + " is not " + command.name);
            require(move.durationMs == uint32_t(std::max(command.transitionMs, 0)),
                    scene.name + ": " + command.name + " has another transition than its script");
            names.push_back(command.name);
            consumed.insert({command.script, command.command});
            report += " " + command.name + "@" + std::to_string(move.startMs) + "+" + std::to_string(move.durationMs);
        }
        shots += names.size();
        if (at < commands.size() && commands[at].follow) defaulted = commands[at].transitionMs;
        std::cout << scene.name << " script " << scene.entrance->script << ' ' << scene.entrance->firstCommand << ":" << report
                  << "; CamDefault " << (scene.followMs ? std::to_string(*scene.followMs) + "+" + std::to_string(scene.followTransitionMs) : "-")
                  << (defaulted ? ", script's " + std::to_string(*defaulted) : ", script has none") << '\n';
        if (scene.followMs) {
            ++follows;
            require(defaulted && uint32_t(std::max(*defaulted, 0)) == scene.followTransitionMs,
                    scene.name + ": CamDefault transition differs from the script");
        }
        // stepCityCamera's CamDefault at 0 ms for a scene without followCameraMs stands for no script command.
        require(size_t(&scene - scenes.data()) >= routeCount || !defaulted || scene.followMs, scene.name + ": the script's CamDefault is not decoded");
        if (names.empty()) continue;

        CityPlayback playback;
        playback.player = CityPlayerPose{(*scene.cameras)[0].second.target, 0};
        CityCameraWorld camera;
        RetailRandom48 random;
        camera.random = &random;
        const CityCameraScene view{opening, terrain, playback};
        cityCameraLoad(camera, view, true);
        cityCameraUpdate(camera, view, 0);
        CityCameraTimeline timeline;
        const auto& moves = *scene.cameras;
        const double endMs = moves.back().startMs + moves.back().durationMs + 100.;
        size_t current = 0;
        Vec fromEye{}, fromTarget{};
        double entered = 0;
        bool any = false;
        constexpr double step = 20;
        for (double ms = 0; ms <= endMs; ms += step) {
            const auto previousEye = camera.manager.node.position, previousTarget = camera.manager.node.target;
            timeline.advance(camera, view, &moves, moves, std::nullopt, 0, ms);
            while (current < moves.size() && moves[current].startMs <= ms) {
                // enterMode's `from` is the current camera's: the previous script camera, whatever the transition reached.
                fromEye = any ? moves[current - 1].second.eye : previousEye;
                fromTarget = any ? moves[current - 1].second.target : previousTarget;
                entered = ms;
                any = true;
                ++current;
            }
            cityCameraUpdate(camera, view, step);
            if (!any) continue;
            ++frames;
            const auto& move = moves[current - 1];
            const float t = move.durationMs ? float(std::min(1., (ms + step - entered) / move.durationMs)) : 1.f;
            const auto eye = add(fromEye, mul(sub(move.second.eye, fromEye), t));
            const auto target = add(fromTarget, mul(sub(move.second.target, fromTarget), t));
            const auto& node = camera.manager.node;
            require(camera.manager.mode == 3 && distance(node.position, eye) < 1 && distance(node.target, target) < 1,
                    scene.name + ": camera off the script's line at " + std::to_string(ms) + " ms by " +
                        std::to_string(distance(node.position, eye)) + " / " + std::to_string(distance(node.target, target)) + " cm");
            // CameraManager's own projection: SceneCamera::Load 0x334fe9 leaves the record's FOV, near and far unread.
            require(std::abs(node.fov - 0.872665f) < 1e-5f && node.nearValue == 50.f && node.farValue == 9000.f,
                    scene.name + ": the projection is not 50 degrees, 50 to 9000 cm");
            const auto& name = names[current - 1];
            if (walls.cutsNearPlane(node.position, node.target, node.fov, node.nearValue, screenAspect)) ++cuts[scene.name + " " + name];
            if (const auto t2 = walls.hit(node.position, node.target); t2 && *t2 < 0.95f) ++blocked[scene.name + " " + name];
        }
        require(current == moves.size(), scene.name + ": a CamSet never ran");
    }
    std::cout << shots << " CamSets, " << follows << " CamDefaults, " << frames << " frames, " << walls.count() << " triangles\n";
    for (const auto script : routeScripts)
        for (size_t i = 0; i < scripts[script].size(); ++i)
            if (scripts[script][i].opcode == 12 && !consumed.count({script, i}))
                std::cout << "CamSet of no CityRender scene: script " << script << " command " << i << ' ' << scripts[script][i].text(1) << '\n';
    // Frames in which the original's own camera (its SceneCamera records on its own line) has the static city inside the
    // near plane's pyramid. Everything else must be clear.
    const std::set<std::string> originalCuts{
        "basketballArrival SceneCamera_c2m601", "basketballArrival SceneCamera_c2m604",
        "postBasketballAmbush SceneCamera_C2M704", "script36Closing SceneCamera_C3M2_10"};
    std::set<std::string> found;
    for (const auto& [name, n] : cuts) {
        std::cout << "near plane in the static city: " << name << " " << n << " frames\n";
        found.insert(name);
    }
    for (const auto& [name, n] : blocked) std::cout << "look-at point hidden by the static city: " << name << " " << n << " frames\n";
    require(found == originalCuts, "the scene cameras inside the static city changed");
}
} // namespace

int main(int argc, char** argv)
{
    try {
        require(argc >= 3 && std::string(argv[1]) == "--assets", "usage: cinematic_cameras_test --assets <root> [--trace <file>...]");
        ResourceFileSystem files(argv[2]);
        const auto city = loadCityAssets(files);
        CityAnimationLibraries libraries(files);
        const auto opening = std::make_unique<CityOpening>(loadCityOpening(files, city, RetailLanguage::english, libraries));
        require(opening->payphone && opening->payphone->postFight.nextCheckpoint, "retail route missing");
        const auto draw = std::make_unique<CityDrawData>(prepareCityView(city, *opening));
        const Walls walls(*draw);
        if (argc > 4 && std::string(argv[3]) == "--trace") return trace(walls, argc - 4, argv + 4);
        testScenes(*opening, city, draw->terrain, walls, decodeRetailScriptProgram(loadCityScriptProgram(files)));
        testCarExit(*opening, draw->terrain);
        std::cout << "cinematic_cameras_test passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "cinematic_cameras_test failed: " << error.what() << '\n';
        return 1;
    }
}
