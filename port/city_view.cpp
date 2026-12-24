#include "city_view.h"
#include "city_blood_splash.h"
#include "city_assets.h"
#include "retail_device_screen.h"
#include "retail_ai.h"
#include "retail_animation.h"
#include "retail_character.h"
#include "retail_character_reload.h" // OG-496: Character::checkForWeaponReload
#include "retail_character_vehicle.h" // OG-537: Character::getOutOfVehicle / exitVehicle (OG-350)
#include "retail_actor_controller.h"
#include "retail_actor_heading.h"
#include "retail_npc.h"
#include "retail_batch_grid.h"
#include "retail_billboard.h"
#include "retail_controls.h" // OG-504: RetailSnipingControls, RetailSniperControlHandler
#include "retail_events.h"
#include "retail_factions.h"
#include "retail_fog.h"
#include "retail_height.h"
#include "retail_jump.h"
#include "retail_material.h"
#include "retail_physics.h"
#include "retail_random48.h"
#include "retail_randomizer.h"
#include "retail_random_position.h" // OG-501: PhysicAttributes::GetNextRandomPos
#include "retail_raycast.h"
#include "retail_scene.h"
#include "retail_script_vm.h"
#include "retail_skin_bounds.h"
#include "retail_skinning.h"
#include "retail_vehicle.h"
#include "retail_visibility.h"
#include "retail_weapon_effects.h"
#include "retail_weapon_manager.h"
#include "retail_world_load.h"
#include "retail_game_object_list.h"
#include "world_host_gs3d.h" // OG-418: GS3DStuff::checkForDespawn of the fight NPCs
#include "world_host_npc_combat_binding.h"
#include "world_host_controls_drive.h" // OG-604: retailDrivingDoorNode (Vehicle +316 / +320)
#include "world_host_npc_vehicle.h" // OG-489: Vehicle::getCollisionRect (NPC::isUnderCar)
#include "world_host_player_attack.h"
#include "world_host_player_frame.h" // OG-442: retailPlayerOnKilledNpc
#include "world_host_player_vehicle.h" // OG-595: retailPlayerSceneRotationFromVehicle
#include "world_host_script_manager.h" // OG-650: retailRelocateLastUsedVehicle
#include "world_host_weapon.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <charconv>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>
#include <utility>

namespace {
using Vec3 = std::array<float, 3>;
using Transform = std::array<Vec3, 4>;
constexpr Transform identity{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {}}};
constexpr float radians = 0.01745329252f;
constexpr CityVehicleCamera defaultVehicleCamera{720, 390, 130, 0, 720};

struct VehicleGearProfile {
    int gearCount;
    std::array<unsigned, 4> shiftSpeeds;
    std::array<float, 5> power;
};

// gameloft::vehicle::gear_profiles, with shift speeds in km/h.
constexpr std::array<VehicleGearProfile, 4> gearProfiles{{
    {5, {50, 90, 130, 160}, {1.7f, 1.5f, 0.9f, 0.5f, 0.25f}},
    {5, {45, 75, 100, 130}, {1.4f, 1.2f, 0.9f, 0.6f, 0.4f}},
    {4, {40, 65, 90}, {0.75f, 0.75f, 1.25f, 0.75f, 0.75f}},
    {5, {40, 75, 110, 130}, {1.3f, 1.3f, 1.f, 0.8f, 0.4f}}
}};

unsigned vehicleSpeedKmh(float cmPerSecond)
{
    return static_cast<unsigned>(std::abs(cmPerSecond) / 100000 * 3600);
}

Vec3 add(const Vec3& a, const Vec3& b)
{
    return {a[0]+b[0], a[1]+b[1], a[2]+b[2]};
}

Vec3 scale(const Vec3& v, float s)
{
    return {v[0]*s, v[1]*s, v[2]*s};
}

float dot(const Vec3& a, const Vec3& b)
{
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

void morphVehicleVertex(const CityScene& model, const CityMorphController& morph,
                        const CityVehiclePose& vehicle, size_t vertex, Vec3& position, Vec3& normal)
{
    // CColladaMorphingMesh starts method 0 at one minus the sum of the target weights.
    const auto basePosition = position, baseNormal = normal;
    const std::array damage{vehicle.rearDeformation, vehicle.frontDeformation};
    for (size_t i = 0; i < morph.targets.size(); ++i) {
        const auto& target = morph.targets[i];
        const float weight = i < damage.size() ? damage[i] : target.weight;
        if (weight == 0) continue;
        const auto& mesh = model.meshes.at(target.mesh);
        const auto reference = morph.method == 0 ? basePosition : Vec3{};
        position = add(position, scale(add(mesh.positions.at(vertex), scale(reference, -1)), weight));
        if (!mesh.normals.empty()) {
            const auto referenceNormal = morph.method == 0 ? baseNormal : Vec3{};
            normal = add(normal, scale(add(mesh.normals.at(vertex), scale(referenceNormal, -1)), weight));
        }
    }
}

Vec3 cross(const Vec3& a, const Vec3& b)
{
    return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
}

Vec3 direction(const Transform& transform, const Vec3& vector)
{
    return add(add(scale(transform[0], vector[0]), scale(transform[1], vector[1])),
               scale(transform[2], vector[2]));
}

Vec3 reflectionDirection(const Transform& transform, const std::array<float, 4>& normal)
{
    return direction(transform, {normal[0], normal[1], normal[2]});
}

void setReflectionNormal(CityVertex& vertex, const Vec3& normal, float available)
{
    vertex.reflectionNormal = {normal[0], normal[1], normal[2], available};
}

Vec3 point(const Transform& transform, const Vec3& vector)
{
    return add(direction(transform, vector), transform[3]);
}

Transform normalTransform(const Transform& transform)
{
    const auto x = cross(transform[1], transform[2]);
    const auto determinant = dot(transform[0], x);
    if (std::abs(determinant) < 1e-12f) return {};
    const auto inverse = 1.f / determinant;
    return {scale(x, inverse), scale(cross(transform[2], transform[0]), inverse),
            scale(cross(transform[0], transform[1]), inverse), {}};
}

std::optional<Transform> inverseTransform(const Transform& transform)
{
    if (std::abs(dot(transform[0], cross(transform[1], transform[2]))) < 1e-12f)
        return std::nullopt;
    const auto normals = normalTransform(transform);
    Transform inverse{};
    for (size_t column = 0; column < 3; ++column)
        for (size_t row = 0; row < 3; ++row)
            inverse[column][row] = normals[row][column];
    inverse[3] = scale(direction(inverse, transform[3]), -1);
    return inverse;
}

Transform compose(const Transform& parent, const Transform& child)
{
    return {direction(parent, child[0]), direction(parent, child[1]),
            direction(parent, child[2]), point(parent, child[3])};
}

Transform affine(const std::array<float, 16>& matrix)
{
    return {{{matrix[0], matrix[1], matrix[2]}, {matrix[4], matrix[5], matrix[6]},
             {matrix[8], matrix[9], matrix[10]}, {matrix[12], matrix[13], matrix[14]}}};
}

RetailSceneMatrix sceneMatrix(const Transform& transform)
{
    return {transform[0][0], transform[0][1], transform[0][2], 0, transform[1][0], transform[1][1], transform[1][2], 0,
            transform[2][0], transform[2][1], transform[2][2], 0, transform[3][0], transform[3][1], transform[3][2], 1};
}

// OG-185: a scene node's relative transform is the original one, retailSceneRelative (the raw
// quaternion-to-matrix path that RetailActorScene and the static scene graph use): the Irrlicht
// rotation sense, scale applied only when it is not unit, no normalization. The former local
// formula rotated every non-skeleton node in the opposite (Hamilton) sense.
Transform nodeTransform(const CityNode& node)
{
    return affine(retailSceneRelative(node));
}

// A pose rotation written by city_view's own channel sampler (sample(): a component lerp) is
// normalized before the original matrix path, as the former formula's 2/|q|^2 factor did.
// Authored rotations stay raw, as in the original scene construction.
Transform sampledNodeTransform(CityNode pose, bool rotationSampled)
{
    if (rotationSampled) {
        const auto& q = pose.rotation;
        if (q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3] < 0.001f)
            throw std::runtime_error("Invalid city node rotation.");
        pose.rotation = retailSceneNormalizeQuaternion(pose.rotation);
    }
    return nodeTransform(pose);
}

// The authored rest pose: every node's model-space absolute transform with no channel applied.
std::vector<Transform> restSkeleton(const CityScene& model)
{
    std::vector<Transform> transforms;
    transforms.reserve(model.nodes.size());
    for (const auto& node : model.nodes)
        transforms.push_back(compose(node.parent < 0 ? identity : transforms.at(node.parent), nodeTransform(node)));
    return transforms;
}

bool finitePosition(const Vec3& position)
{
    return std::isfinite(position[0]) && std::isfinite(position[1]) && std::isfinite(position[2]);
}

const CityMesh& skinSourceMesh(const CityScene& model, const CitySkin& skin)
{
    const auto mesh = std::find_if(model.meshes.begin(), model.meshes.end(),
        [&](const CityMesh& entry) { return entry.name == skin.meshName; });
    if (mesh == model.meshes.end()) throw std::runtime_error("No city skin geometry " + skin.meshName);
    return *mesh;
}

// The skin's immediate morph source: the controller named by SSkin+0 (sourceUid). Hand-built skins
// without that UID name the morph by its source geometry.
const CityMorphController* skinMorph(const CityScene& model, const CitySkin& skin)
{
    const auto& controllers = model.morphControllers;
    const auto morph = std::find_if(controllers.begin(), controllers.end(), [&](const CityMorphController& entry) {
        return skin.sourceUid.empty() ? entry.source == skin.meshName : entry.name == skin.sourceUid;
    });
    return morph == controllers.end() ? nullptr : &*morph;
}

// OG-185: the original CColladaSkinnedMesh::skin over the current source streams (the vehicle's
// damage morph first, when a vehicle pose is given), through the one ported kernel
// (retailSkinVertexRange, SKINNING.md). The palette is RetailActorSceneMesh::prepareSkinMatrices'
// arithmetic: joint absolute * inverse bind, then * bind shape. The output is model space
// (the original draws it with WORLD = identity). A vertex whose influences total zero keeps the
// original nonfinite result.
RetailSkinningOutput skinModelVertices(const CityScene& model, const CitySkin& skin,
                                       const std::vector<Transform>& transforms, const CityVehiclePose* vehicle)
{
    const auto& mesh = skinSourceMesh(model, skin);
    std::vector<RetailSkinningMatrix> palette;
    palette.reserve(skin.joints.size());
    for (const auto& joint : skin.joints)
        palette.push_back(retailSceneMultiply(retailSceneMultiply(sceneMatrix(transforms.at(joint.node)),
                                                                  joint.inverseBind), skin.bindShape));
    auto positions = mesh.positions;
    auto normals = mesh.normals;
    if (const auto* morph = vehicle ? skinMorph(model, skin) : nullptr) {
        for (size_t i = 0; i < positions.size(); ++i) {
            Vec3 normal = normals.empty() ? Vec3{} : normals[i];
            morphVehicleVertex(model, *morph, *vehicle, i, positions[i], normal);
            if (!normals.empty()) normals[i] = normal;
        }
    }
    if (!normals.empty() && !mesh.floatNormals)
        throw std::runtime_error("Unsupported original skin over packed normals: " + skin.meshName);
    RetailSkinningOutput output;
    output.positions.resize(positions.size());
    if (!normals.empty()) output.normals.resize(normals.size());
    retailSkinVertexRange(RetailVertexStreams{mesh.name, positions, normals, mesh.floatNormals}, skin, palette,
                          0, positions.size(), output);
    return output;
}

// `angles` and `yaw` are pose angles (degrees), the front (sin yaw, -cos yaw): an authored rotation goes through
// authoredPoseRotation (OG-659).
Transform placementTransform(const Vec3& position, const Vec3& angles, const Vec3& factors, float yaw)
{
    const float sx = std::sin(angles[0] * radians), cx = std::cos(angles[0] * radians);
    const float sy = std::sin(angles[1] * radians), cy = std::cos(angles[1] * radians);
    const float sz = std::sin(yaw * radians), cz = std::cos(yaw * radians);
    return {scale({cy*cz, cy*sz, -sy}, factors[0]),
            scale({sx*sy*cz-cx*sz, sx*sy*sz+cx*cz, sx*cy}, factors[1]),
            scale({cx*sy*cz+sx*sz, cx*sy*sz-sx*cz, cx*cy}, factors[2]), position};
}

Transform vehicleTransform(const CityActor& actor, const CityVehiclePose& vehicle)
{
    auto angles = authoredPoseRotation(actor.rotationDegrees);
    angles[0] += vehicle.chassisTilt[0];
    angles[1] += vehicle.chassisTilt[1];
    return placementTransform(vehicle.position, angles, actor.scale, vehicle.yaw);
}

Transform actorTransform(const CityActor& actor, const CityPlayerPose* player = nullptr)
{
    const auto rotation = authoredPoseRotation(actor.rotationDegrees);
    return placementTransform(player ? player->position : actor.position, rotation, actor.scale,
                              player ? player->yaw : rotation[2]);
}

const CityActor& openingPlayer(const CityOpening& opening)
{
    const auto player = std::find_if(opening.actors.begin(), opening.actors.end(),
                                     [](const CityActor& actor) { return actor.name == "Player"; });
    if (player == opening.actors.end()) throw std::runtime_error("Missing player for the opening.");
    return *player;
}

}

std::vector<CityTimelineBlock> cityTimelineBlocks(const CityMissionCinematic& scene)
{
    std::vector<CityTimelineBlock> blocks;
    if (!scene.cinematicStart) {
        if (scene.cinematicEnd)
            throw std::logic_error("OG-539: a timeline cinematic holds a CinematicEnd (16) without its CinematicStart (15).");
        return blocks;
    }
    blocks.push_back({scene.cinematicStart->timeMs, false});
    blocks.push_back({scene.cinematicEnd ? scene.cinematicEnd->timeMs : scene.durationMs, true});
    if (blocks[1].timeMs < blocks[0].timeMs || blocks[1].timeMs > scene.durationMs)
        throw std::logic_error("OG-539: a timeline cinematic's CinematicEnd (16) precedes its CinematicStart (15) or "
                               "follows its end.");
    return blocks;
}

std::vector<CityTimelineBlock> cityTimelineBlocks(const CityPayphoneRoute& route)
{
    if (route.cinematicEndMs < route.cinematicStartMs || route.cinematicEndMs > route.cinematicDurationMs)
        throw std::logic_error("OG-539: script 17's payphone CinematicEnd (16) precedes its CinematicStart (15) or "
                               "follows its end.");
    return {{route.cinematicStartMs, false}, {route.cinematicEndMs, true}};
}

bool cityTimelineBlockReleased(int32_t state, size_t index)
{
    switch (index) {
    case 0: return state == 2; // CinematicStart 0x33b62c: +16 == 2
    case 1: return state == 0; // CinematicEnd 0x33b3f4: +16 == 0
    default: throw std::logic_error("OG-539: a timeline cinematic block other than its CinematicStart / CinematicEnd.");
    }
}

std::vector<int32_t> cityTimelineCinematicStates(int32_t state, CityTimelineCinematicPhase& phase, const void* scene,
                                                 bool startReached, bool endReached, bool barsSpan, bool skipping)
{
    std::vector<int32_t> states;
    if (scene != phase.scene) {
        // A scene that left before its CinematicEnd ran (its 16 is the scene's last command, which ends the scene in
        // the same frame, or another scene replaced it): CinematicEnd's 3, then the bar switch's State3 -> State0.
        if (phase.started && !phase.ended) states.insert(states.end(), {3, 0});
        phase = {scene, false, false};
    }
    if (!scene) return states;
    if (!phase.started && startReached) {
        const int32_t current = states.empty() ? state : states.back();
        if (current != 0)
            throw std::logic_error("OG-502: a timeline cinematic starts while ScriptManager +16 is " +
                                   std::to_string(current) + " without one running.");
        states.push_back(1); // CinematicStart
        phase.started = true;
    }
    if (phase.started && !phase.ended && endReached) {
        // CinematicEnd; OG-539: the bar switch's State3 -> State0 follows once the +84 animation is over
        // (stepCityCinematicBars), or at once without the bars span.
        // OG-541: a skipped 16 runs setState(0) right after its setState(3) (0x33cafe..0x33cb04).
        if (barsSpan && !skipping) states.push_back(3);
        else states.insert(states.end(), {3, 0});
        phase.ended = true;
    }
    return states;
}

CityStartupPlayback::CityStartupPlayback(CityScriptProgram program, uint32_t startupScript)
    : scripts(std::move(program)), startupScript(startupScript)
{
    scripts.reset(0, false, startupScript);
}

uint32_t CityStartupPlayback::beginMission(uint32_t script)
{
    std::optional<uint32_t> selected;
    RetailMissionHooks host{};
    host.setFadeOpacity = [&](uint8_t alpha) { opacity = alpha; };
    host.missionState = [] { return 0; };
    host.startMission = [&](uint32_t id, int32_t) { selected = id; };
    // The Script VM (OG-115) reads these for FadeOut and MissionStart: the startup has left its
    // cinematic, gameplay input is routed again, and no in-game menu is open.
    host.cinematicPhase = [&] { return phase; };
    host.controlsLocked = [] { return false; };
    host.menuDepth = [] { return 0; };
    scripts.execute(script, 0, 0, [](const CityScriptCommand&, int32_t) { return false; },
                    [] {}, [] {}, false, nullptr, {}, &host);
    if (!selected) throw std::runtime_error("Retail opening did not request a mission title.");
    return *selected;
}

bool CityStartupPlayback::advance(const CityOpening& opening, double deltaMs,
                                  const std::function<void(const CityAudioCue&)>& audio, bool skipRequested)
{
    const auto before = static_cast<int64_t>(timeMs);
    timeMs += std::clamp(deltaMs, 0., 1000.);
    const auto elapsed = static_cast<int32_t>(static_cast<int64_t>(timeMs) - before);
    using Phase = RetailCinematicPhase;
    // The retail manager advances these two phases on the next update, before running scripts.
    // OG-502: each store is a ScriptManager::setState call (stateChanges).
    const auto store = [&](Phase value) {
        phase = value;
        stateChanges.push_back(static_cast<int32_t>(value));
    };
    if (phase == Phase::enteringStartup) store(Phase::startup);
    if (phase == Phase::leavingStartup) store(Phase::gameplay);
    const bool skip = skipRequested && phase == Phase::startup;
    RetailMissionHooks host{};
    host.cinematicPhase = [&] { return phase; };
    host.setCinematicPhase = [&](Phase requested, bool skipping) {
        // A skipped CinematicEnd (18) is setState(6) and then setState(0) (retail_script_vm 0x33b43c); this playback
        // leaves the skipped 6 at once.
        phase = skipping && requested == Phase::leavingStartup ? Phase::gameplay : requested;
        stateChanges.push_back(static_cast<int32_t>(requested));
    };
    host.selectCamera = [&](const CityScriptCamera& command) {
        if (!command.scene) throw std::runtime_error("Unexpected default camera during retail startup.");
        const auto& target = opening.namedCameras.at(*command.scene);
        const auto from = selectedCamera ? selectedCamera->second : target;
        selectedCamera = CityCameraMove{from, target, static_cast<uint32_t>(timeMs),
                                        static_cast<uint32_t>(std::max(0, command.transitionMs))};
        // OG-148: the host's CameraManager performs setSceneCamera + enterMode(3).
        cameraCommands.push_back(command);
    };
    host.setFadeOpacity = [&](uint8_t alpha) { opacity = alpha; };
    host.selectCinematicAnimation = [&](int32_t animation) {
        // BARS_DOWN and BARS_UP both reference a single BARS frame in the retail atlas.
        if (animation > 1) throw std::runtime_error("Unsupported startup cinematic animation " + std::to_string(animation));
        barsVisible = animation >= 0;
    };
    // The Script VM (OG-115) reads these: during the startup no mission runs, no in-game menu is
    // open, player input is not routed, and the player stands on foot without scripted movement.
    host.missionState = [] { return 0; };
    host.menuDepth = [] { return 0; };
    host.controlsLocked = [] { return true; };
    host.playerScriptedMovement = [] { return false; };
    RetailTravelHooks travel;
    travel.occupiedVehicle = [] { return std::string_view{}; };
    scripts.execute(startupScript, elapsed, 0, [](const CityScriptCommand& command, int32_t) -> bool {
        throw std::runtime_error("Unsupported retail startup opcode " + std::to_string(command.opcode));
    }, [] {}, [] {}, skip, &travel, audio, &host);
    if (scripts.state(startupScript) != RetailScriptState::locked) return false;
    if (scripts.state(opening.nextScript) != RetailScriptState::active)
        throw std::runtime_error("Retail startup did not activate the opening mission script.");
    return true;
}

static CityParticleFrame vehicleAttachmentFrame(const CityActor& actor, const CityVehiclePose& vehicle,
                                                const CityNode& node)
{
    auto anchor = nodeTransform(node);
    for (auto parent = node.parent; parent >= 0; parent = actor.model.nodes.at(parent).parent)
        anchor = compose(nodeTransform(actor.model.nodes.at(parent)), anchor);
    const auto frame = compose(vehicleTransform(actor, vehicle), anchor);
    return {frame[3], {frame[0], frame[1], frame[2]}};
}

std::optional<std::array<CityParticleFrame, 2>> cityVehicleLightFrames(const CityActor& actor,
    const CityVehiclePose& vehicle, const std::vector<CityWheelRange>& wheels,
    const std::vector<float>& wheelOffsets)
{
    if (!actor.lights) return {};
    const auto& mounts = actor.lights->mountNodes;
    std::array frames{vehicleAttachmentFrame(actor, vehicle, actor.model.nodes.at(mounts[0])),
                      vehicleAttachmentFrame(actor, vehicle, actor.model.nodes.at(mounts[1]))};
    // Vehicle::UpdatePhysic adds the right and left rear wheel heights to mounts 01 and 02.
    const auto up = vehicleTransform(actor, vehicle)[2];
    const float length = std::sqrt(dot(up, up));
    for (size_t i = 0; i < wheelOffsets.size(); ++i) {
        const auto& wheel = wheels.at(i);
        if (!wheel.steers && length > 0) {
            auto& frame = frames[wheel.left ? 1 : 0];
            frame.origin = add(frame.origin, scale(up, wheelOffsets[i] / length));
        }
    }
    return frames;
}

void poseCityVehicleLight(const CityVehicleLightMesh& mesh, const CityParticleFrame& frame,
                          float opacity, CityVertex* vertices)
{
    const Transform transform{frame.axes[0], frame.axes[1], frame.axes[2], frame.origin};
    const auto normals = normalTransform(transform);
    for (const auto& placement : mesh.nodes)
        placement.node->origin = point(transform, placement.sourceOrigin);
    for (size_t i = 0; i < mesh.source.size(); ++i) {
        const auto& source = mesh.source[i];
        auto& vertex = vertices[mesh.firstVertex + i];
        vertex.position = point(transform, source.position);
        vertex.normal = direction(normals, source.normal);
        setReflectionNormal(vertex, reflectionDirection(transform, source.reflectionNormal), source.reflectionNormal[3]);
        vertex.color[3] = source.color[3] * opacity;
    }
}

std::optional<CityParticleFrame> cityVehicleSmokeFrame(const CityActor& actor, const CityVehiclePose& vehicle)
{
    const auto& nodes = actor.model.nodes;
    const auto marker = std::find_if(nodes.begin(), nodes.end(), [](const CityNode& node) {
        return node.name == "dummy_p_smoke_00-node";
    });
    if (marker == nodes.end()) return {};
    return vehicleAttachmentFrame(actor, vehicle, *marker);
}

size_t poseCityParticles(const RetailParticleSystem& system, const std::array<float, 16>& view,
                         uint32_t materialColor, CityVertex* vertices)
{
    // OG-160: the original PRenderDataBillboardModel::getRenderData 0x2aa7a1 quads over the
    // driver ETS_VIEW matrix, expanded through its index list into the city's nonindexed
    // triangle list (6 vertices per particle).
    std::vector<RetailParticleVertex> quads;
    std::vector<uint16_t> indices;
    system.renderData(view, materialColor, quads, indices);
    for (const auto index : indices) {
        const auto& source = quads.at(index);
        CityVertex vertex{source.position, source.uv, retailMaterialRgba(source.color)};
        vertex.normal = source.normal;
        *vertices++ = vertex;
    }
    return indices.size();
}

float retailMissionRevealBrightness(double elapsedMs)
{
    constexpr int durationMs = 1000;
    const auto remaining = durationMs - static_cast<int>(std::clamp(elapsedMs, 0., double(durationMs)));
    return (255 - remaining * 255 / durationMs) / 255.f;
}

float cityOpeningBrightness(const CityOpening& opening, double elapsedMs)
{
    return cityTrackBrightness(opening.fades, elapsedMs);
}

float cityTrackBrightness(const std::vector<CityFade>& fades, double elapsedMs)
{
    const auto next = std::upper_bound(fades.begin(), fades.end(), elapsedMs,
        [](double time, const CityFade& fade) { return time < fade.startMs; });
    if (next == fades.begin()) return 1;
    const auto& fade = *std::prev(next);
    const auto amount = fade.durationMs ? static_cast<float>(
        std::clamp((elapsedMs - fade.startMs) / fade.durationMs, 0., 1.)) : 1.f;
    return fade.fadeIn ? amount : 1 - amount;
}

namespace {
void appendStaticPlane(CityTerrain& terrain, const CityMesh& mesh, const Transform& transform)
{
    if (mesh.positions.size() != 4 || mesh.buffers.empty()) return;
    const auto& indices = mesh.buffers.front().indices;
    std::array<Vec3, 4> positions;
    for (size_t i = 0; i < positions.size(); ++i) positions[i] = point(transform, mesh.positions[i]);
    std::array<std::array<unsigned, 4>, 4> edges{};
    bool steep = false;
    for (size_t i = 0; i < indices.size(); i += 3) {
        const auto a = indices[i], b = indices[i + 1], c = indices[i + 2];
        const auto normal = cross(add(positions[b], scale(positions[a], -1)),
                                  add(positions[c], scale(positions[a], -1)));
        if (std::abs(normal[2]) < std::hypot(normal[0], normal[1]) * 0.5f) {
            terrain.walls.push_back({positions[a], positions[b], positions[c]});
            steep = true;
        }
        ++edges[std::min(a, b)][std::max(a, b)];
        ++edges[std::min(b, c)][std::max(b, c)];
        ++edges[std::min(c, a)][std::max(c, a)];
    }
    if (steep) return;

    // Retail creates an XY polygon. Give its perimeter finite height for the native wall solver.
    constexpr float halfHeight = 100.f;
    for (size_t i = 0; i < positions.size(); ++i) {
        for (size_t j = i + 1; j < positions.size(); ++j) {
            if (edges[i][j] != 1) continue;
            const auto lowerA = add(positions[i], {0, 0, -halfHeight});
            const auto lowerB = add(positions[j], {0, 0, -halfHeight});
            const auto upperA = add(positions[i], {0, 0, halfHeight});
            const auto upperB = add(positions[j], {0, 0, halfHeight});
            terrain.walls.push_back({lowerA, lowerB, upperB});
            terrain.walls.push_back({lowerA, upperB, upperA});
        }
    }
}

void appendJumpRamp(CityTerrain& terrain, const CityMesh& mesh, const Transform& transform)
{
    if (mesh.positions.size() != 4 || mesh.buffers.empty()) return;
    const auto& indices = mesh.buffers.front().indices;
    if (indices.size() != 6) return;
    auto& ramp = terrain.jumpRamps.emplace_back();
    for (size_t i = 0; i < indices.size(); ++i)
        ramp[i / 3][i % 3] = point(transform, mesh.positions[indices[i]]);
}

const CityMesh* localMesh(const CityScene& model, const CityNode& node)
{
    for (const auto& reference : node.geometry) {
        if (!reference.sourcePath.empty()) continue;
        const auto mesh = std::find_if(model.meshes.begin(), model.meshes.end(),
            [&](const CityMesh& candidate) { return candidate.name == reference.meshName; });
        if (mesh != model.meshes.end()) return &*mesh;
    }
    return nullptr;
}

void appendModelCollision(CityTerrain& terrain, const CityScene& model, const Transform& placement)
{
    std::vector<Transform> transforms;
    transforms.reserve(model.nodes.size());
    for (const auto& node : model.nodes) {
        const auto& parent = node.parent >= 0 ? transforms.at(node.parent) : placement;
        transforms.emplace_back(compose(parent, nodeTransform(node)));
    }
    const auto marker = [](const CityNode& node) {
        return node.name.find("Jump") != std::string::npos || node.name.find("Plane") != std::string::npos;
    };
    // OG-425: GS3DStuff::AddXRef's FindAMesh 0x2dc175 (the first mesh node in preorder whose UID has neither
    // "Plane" nor "Jump") is CreateStaticBodies' transform node: its absolute transformation and
    // getTransformedBoundingBox (transformBoxEx of its SMesh box) are the body branch's placement values.
    std::optional<size_t> transformNode;
    for (size_t n = 0; n < model.nodes.size() && !transformNode; ++n)
        if (!marker(model.nodes[n]) && localMesh(model, model.nodes[n])) transformNode = n;
    const auto owner = model.path + "#" + std::to_string(terrain.staticBodies.size());
    for (size_t n = 0; n < model.nodes.size(); ++n) {
        const auto& node = model.nodes[n];
        const auto& transform = transforms[n];
        const bool jump = node.name.find("Jump") != std::string::npos;
        if (!jump && node.name.find("Plane") == std::string::npos) continue;
        for (const auto& reference : node.geometry) {
            if (!reference.sourcePath.empty()) continue;
            const auto mesh = std::find_if(model.meshes.begin(), model.meshes.end(),
                [&](const CityMesh& candidate) { return candidate.name == reference.meshName; });
            if (mesh == model.meshes.end()) continue;
            if (jump) appendJumpRamp(terrain, *mesh, transform);
            else appendStaticPlane(terrain, *mesh, transform);
            // OG-425: the body branch (a four-vertex mesh buffer 0) of CreateStaticBodies 0x2ddf79.
            if (mesh->positions.size() != 4 || mesh->buffers.empty()) continue;
            if (!transformNode)
                throw std::runtime_error("GS3DStuff::CreateStaticBodies 0x2ddf79: " + model.path +
                                         " has a marker but no FindAMesh transform node (original NULL dereference).");
            const auto* placementMesh = localMesh(model, model.nodes[*transformNode]);
            CityStaticBodySource source;
            source.jump = jump;
            source.identity = owner + "/" + std::to_string(n) + "/" + mesh->name;
            source.ownerIdentity = owner;
            source.uid = jump ? node.name : mesh->name;
            for (size_t k = 0; k < 4; ++k) source.verticesCm[k] = mesh->positions[k];
            source.current = sceneMatrix(transform);
            source.placement = sceneMatrix(transforms[*transformNode]);
            if (!jump) {
                const auto& indices = mesh->buffers.front().indices;
                if (indices.size() < 6)
                    throw std::runtime_error("GS3DStuff::CreateStaticBodies 0x2de456..0x2de4c2 reads getIndices()[3..5] "
                                             "past the index buffer of Plane marker " + source.identity + ".");
                source.indices345 = {indices[3], indices[4], indices[5]};
                if (!placementMesh->rawBoundsCm)
                    throw std::runtime_error("CreateStaticBodies Plane transform node of " + model.path +
                                             " has no SMesh box for getTransformedBoundingBox.");
                source.placementBox = retailSceneTransformBoxEx(source.placement, *placementMesh->rawBoundsCm);
            }
            terrain.staticBodies.push_back(std::move(source));
        }
    }
}

} // namespace

void cityLevelObjectMaterialFlags(RetailMaterialState& state)
{
    // LevelObject::Load 0x3170d2 / 0x3170dc / 0x3170ea, grabSceneNode 0x316c8e / 0x316c98 / 0x316ca2,
    // showHighlight 0x316d54 / 0x316d5e / 0x316d68.
    state.setFlag(2, true);
    state.setFlag(4, true);
    state.setFlag(16, true);
}

void cityVehicleShadowMaterialFlags(RetailMaterialState& state)
{
    // Vehicle::setupSceneNode 0x309c06 / 0x309c12 / 0x309c1c; Vehicle::Load 0x3102ca / 0x3102d6 / 0x3102e0.
    state.setFlag(0x400, false);
    state.setFlag(0x200, false);
    state.setFlag(4, true);
}

void cityLevelObjectSurfaceFlags(RetailMaterialState& state, const CityLevelObjectSurface& surface)
{
    if (!surface.vehicle) {
        cityLevelObjectMaterialFlags(state);
        return;
    }
    if (surface.shadowSubtree && surface.carBodySubtree)
        throw std::logic_error("A vehicle surface is under both shadow-node and car_body-node.");
    if (surface.pooledScene) {
        // SceneNodeManager::grab 0x322389 runs Vehicle::setupSceneNode (shadow flags, shadow moved
        // to the device root) before LevelObject::grabSceneNode's recursion over the scene root.
        if (surface.shadowSubtree) cityVehicleShadowMaterialFlags(state);
        else cityLevelObjectMaterialFlags(state);
    } else {
        // Vehicle::Load 0x30ff66: LevelObject::Load over the whole scene, then the shadow block.
        cityLevelObjectMaterialFlags(state);
        if (surface.shadowSubtree) cityVehicleShadowMaterialFlags(state);
    }
    // Vehicle::enableBackfaceCulling(true) 0x308054 on +692 (car_body-node): grabSceneNode 0x310864
    // or Vehicle::Load 0x3103a2.
    if (surface.carBodySubtree) state.setFlag(0x200, true);
}

bool cityLevelObjectFogged(const CityLevelObjectSurface& surface)
{
    RetailMaterialState state;
    cityLevelObjectSurfaceFlags(state, surface);
    return retailMaterialFogEnabled(state);
}

bool cityVehicleScenePooled(const CityAssets& city, const std::string& name)
{
    for (const auto& district : city.districts)
        for (const auto& vehicle : district.vehicles)
            if (vehicle.name == name) {
                if (vehicle.model.empty())
                    throw std::runtime_error("Vehicle record without a scene model: " + name);
                // LevelObject::Load step 3: node name -> constructNode; flags4 & 0x200 -> pool;
                // otherwise constructScene.
                return vehicle.node.empty() && (static_cast<uint32_t>(vehicle.objectFields[0]) & 0x200u);
            }
    throw std::runtime_error("No district vehicle record for the placed vehicle " + name);
}

void cityVehicleGrabChildFlags(RetailMaterialState& state, CityVehicleEffectChild child)
{
    switch (child) {
    case CityVehicleEffectChild::smoke:
        state.setFlag(2, false); // 0x310676
        return;
    case CityVehicleEffectChild::fire:
        return; // only SetMaterialType(13) at 0x31068a
    case CityVehicleEffectChild::carLight:
        state.setFlag(0x200, false); // _resetLights 0x30807a / 0x308086 / 0x3080dc / 0x3080e8
        state.setFlag(2, false);     // _resetLights 0x308090 / 0x30809a / 0x3080f2 / 0x3080fc
        return;
    case CityVehicleEffectChild::siren:
        state.setFlag(2, false); // 0x31069a
        return;
    }
    throw std::logic_error("Unknown vehicle effect child.");
}

void cityVehicleEffectChildFlags(RetailMaterialState& state, CityVehicleEffectChild child,
                                 const std::vector<bool>& laterGrabs)
{
    cityVehicleGrabChildFlags(state, child);
    for (const bool grabbedAgain : laterGrabs) {
        cityLevelObjectMaterialFlags(state); // the re-grab's 0x316c8e / 0x316c98 / 0x316ca2 recursion
        if (grabbedAgain) cityVehicleGrabChildFlags(state, child);
    }
}

void cityLoadExplosionMaterialFlags(RetailMaterialState& state)
{
    state.setFlag(2, false);  // 0x32f68e
    state.setFlag(16, true);  // 0x32f698
}

namespace {

// OG-511: the car model's four wheel nodes (Vehicle::Load's +676..+688: the bindSceneNodes UIDs) whose meshes
// Vehicle::hideWheels hides. OG-691: and which turn the wheels.
bool cityVehicleWheelNode(const CityNode& node)
{
    return node.name == "wheel_front_left-node" || node.name == "wheel_front_right-node" ||
           node.name == "wheel_back_left-node" || node.name == "wheel_back_right-node";
}

void appendScene(CityDrawData& draw, const CityAssets& city, const CityScene& scene,
                 const Transform& root, uint32_t startMs, const CityActor* actor = nullptr,
                 size_t actorIndex = 0, CityVehicleGeometry* vehicle = nullptr,
                 std::vector<CityCheckpointMesh>* markerMeshes = nullptr,
                 bool district = false, bool staticCollision = false, bool levelObject = false,
                 std::vector<CitySpawnNodeRange>* nodeRanges = nullptr, bool restSkinning = true)
{
    std::vector<Transform> transforms;
    transforms.reserve(scene.nodes.size());
    enum class VehiclePart { other, interior, exterior };
    std::vector<VehiclePart> vehicleParts;
    if (vehicle) vehicleParts.reserve(scene.nodes.size());
    // OG-238: a Vehicle's shadow-node subtree, which Vehicle::setupSceneNode moved to the device
    // root before the grab's SetMaterialFlag(root, 16, true) recursion (cityLevelObjectFogged).
    // OG-263: the full LevelObject / Vehicle flag sequence (cityLevelObjectSurfaceFlags), which
    // also needs the car_body-node (+692) subtree and whether the vehicle scene is pooled.
    const bool vehicleObject = actor && actor->vehicleHealth.has_value();
    const bool pooledScene = levelObject && vehicleObject ? cityVehicleScenePooled(city, actor->name) : true;
    std::vector<bool> vehicleShadow, vehicleCarBody;
    vehicleShadow.reserve(scene.nodes.size());
    vehicleCarBody.reserve(scene.nodes.size());
    for (size_t nodeIndex = 0; nodeIndex < scene.nodes.size(); ++nodeIndex) {
        const auto& node = scene.nodes[nodeIndex];
        const auto& parent = node.parent >= 0 ? transforms.at(node.parent) : root;
        const auto transform = compose(parent, nodeTransform(node));
        transforms.push_back(transform);
        vehicleShadow.push_back(vehicleObject &&
            (node.name == "shadow-node" || (node.parent >= 0 && vehicleShadow.at(node.parent))));
        vehicleCarBody.push_back(vehicleObject &&
            (node.name == "car_body-node" || (node.parent >= 0 && vehicleCarBody.at(node.parent))));
        const auto normals = normalTransform(transform);
        const auto firstNodeVertex = draw.vertices.size();
        auto part = VehiclePart::other;
        if (vehicle) {
            if (node.name == "interior-node") part = VehiclePart::interior;
            else if (node.name == "car_body-node") part = VehiclePart::exterior;
            else if (node.parent >= 0) part = vehicleParts.at(node.parent);
            vehicleParts.push_back(part);
        }
        std::set<std::string_view> collisionSources;
        for (const auto& geometry : node.geometry) {
            const auto renderNode = std::make_shared<CitySurfaceNode>(CitySurfaceNode{transform[3]});
            // The game changes the first render child of shadow-node to layer 1.
            if ((actor || vehicle) && node.name == "shadow-node" && &geometry == &node.geometry.front())
                renderNode->renderingLayer = 1;
            if (vehicle) vehicle->nodes.push_back({renderNode, transform[3]});
            const auto& meshLibrary = cityGeometryLibrary(city, scene, geometry);
            const auto& library = meshLibrary.meshes;
            const auto mesh = std::find_if(library.begin(), library.end(), [&](const CityMesh& candidate) {
                return candidate.name == geometry.meshName;
            });
            if (mesh == library.end()) throw std::runtime_error("No city mesh " + geometry.meshName);
            // CreateStaticBodies hides authored Plane nodes and uses their quads as collision proxies.
            const bool jump = node.name.find("Jump") != std::string::npos;
            if (district && (jump || node.name.find("Plane") != std::string::npos)) {
                if (staticCollision) {
                    if (jump) appendJumpRamp(draw.terrain, *mesh, transform);
                    else appendStaticPlane(draw.terrain, *mesh, transform);
                }
                continue;
            }
            // AddXRef builds collision from the placed external scene, including its hidden nodes.
            if (staticCollision && !geometry.sourcePath.empty() && collisionSources.insert(geometry.sourcePath).second)
                appendModelCollision(draw.terrain, meshLibrary, transform);
            const auto base = static_cast<uint32_t>(draw.vertices.size());
            // OG-185: a skinned actor mesh draws the software-skinned stream (the original skin
            // node's render always uses it while skinning is enabled), here at the authored rest
            // pose; poseCityActors re-skins the same range for animated clips.
            std::optional<size_t> skinIndex;
            std::optional<RetailSkinningOutput> restSkin;
            if (actor && geometry.sourcePath.empty()) {
                for (size_t i = 0; i < actor->skins.size() && !skinIndex; ++i)
                    if (actor->skins[i].meshName == mesh->name) skinIndex = i;
                if (skinIndex && restSkinning) { // OG-546: false: a car whose skinning is off until a door opens
                    if (&scene != &actor->model) throw std::runtime_error("City actor skin outside its model.");
                    restSkin = skinModelVertices(scene, actor->skins[*skinIndex], restSkeleton(scene), nullptr);
                }
            }
            if (vehicle && geometry.sourcePath.empty()) {
                for (size_t i = 0; i < scene.morphControllers.size(); ++i) {
                    const auto& morph = scene.morphControllers[i];
                    if (morph.source != mesh->name) continue;
                    if (morph.method > 1 || std::any_of(morph.targets.begin(), morph.targets.end(),
                        [&](const CityMorphController::Target& target) {
                            const auto& shape = scene.meshes.at(target.mesh);
                            return shape.positions.size() != mesh->positions.size() ||
                                   shape.normals.size() != mesh->normals.size();
                        })) throw std::runtime_error("Unsupported vehicle morph layout " + morph.name);
                    // A morph under the mesh's skin is that skin's current source: poseCityVehicle
                    // skins its output, which is model space, so its world is the actor placement.
                    const bool skinned = skinIndex && skinMorph(scene, actor->skins[*skinIndex]) == &morph;
                    vehicle->vehicleMorphs.push_back({base, static_cast<size_t>(mesh - library.begin()), i,
                                                      skinned ? root : transform,
                                                      skinned ? skinIndex : std::nullopt});
                }
            }
            if (markerMeshes) markerMeshes->push_back({transforms.size() - 1, base, mesh->positions, mesh->normals, renderNode});
            if (actor && geometry.sourcePath.empty()) {
                for (size_t i = 0; i < actor->skins.size(); ++i)
                    if (actor->skins[i].meshName == mesh->name) draw.skins.push_back({actorIndex, i, base, renderNode, nodeIndex});
            }
            const auto rootNormals = normalTransform(root);
            for (size_t i = 0; i < mesh->positions.size(); ++i) {
                const auto uv = mesh->texCoords.empty() ? std::array<float, 2>{} : mesh->texCoords[i];
                CityVertex vertex{point(transform, mesh->positions[i]), uv};
                if (!mesh->colors.empty()) vertex.color = mesh->colors[i];
                if (!mesh->auxiliaryTexCoords.empty()) vertex.auxiliaryUv = mesh->auxiliaryTexCoords[i];
                if (!mesh->normals.empty()) {
                    vertex.normal = direction(normals, mesh->normals[i]);
                    setReflectionNormal(vertex, direction(transform, mesh->normals[i]), mesh->floatNormals ? 1.f : 0.f);
                }
                if (restSkin) {
                    // poseSkinnedMesh's placement of the model-space skin output.
                    vertex.position = point(root, restSkin->positions[i]);
                    if (!restSkin->normals.empty()) {
                        vertex.normal = direction(rootNormals, restSkin->normals[i]);
                        setReflectionNormal(vertex, direction(root, restSkin->normals[i]), 1.f);
                    }
                }
                draw.vertices.push_back(vertex);
            }
            // OG-185: an actor mesh's triangles go through the shared nonfinite-vertex rule
            // (cityAppendDrawnTriangles, also used by retailActorSceneDrawList). A skin vertex
            // whose influences total zero is nonfinite in every pose, so the rest-pose set holds.
            const bool actorMesh = actor && geometry.sourcePath.empty();
            const auto drawnPosition = [&](size_t index) -> const Vec3& { return draw.vertices.at(base + index).position; };
            for (size_t i = 0; i < mesh->buffers.size(); ++i) {
                const auto& buffer = mesh->buffers[i];
                const auto material = resolveCityMaterial(city, scene, meshLibrary, geometry, *mesh, i);
                // The retail city loader assigns trans_alphach_ref to these atlases.
                const auto mode = citySurfaceMaterialMode(material, district);
                if (!cityMaterialModeSupported(mode))
                    throw std::runtime_error("Unsupported original material mode " +
                        std::to_string(static_cast<uint32_t>(mode)) + " in " + meshLibrary.path);
                const bool twoStage = mode == CityMaterialMode::lightmap || mode == CityMaterialMode::reflection ||
                    mode == CityMaterialMode::transparentReflection;
                if (twoStage && !material.texture.empty() && mesh->texCoords.empty())
                    throw std::runtime_error("Unsupported original current-coordinate fallback without authored UV0.");
                const bool secondBound = !material.additionalTextures.empty() && !material.additionalTextures[0].empty();
                const bool generatesUv = mode != CityMaterialMode::lightmap && mesh->floatNormals && !mesh->normals.empty();
                if (twoStage && secondBound && !generatesUv && mesh->auxiliaryTexCoords.empty())
                    throw std::runtime_error("Unsupported original current-coordinate fallback without authored UV1.");
                const bool alphaTest = mode == CityMaterialMode::alphaReference;
                const auto firstIndex = draw.indices.size();
                if (actorMesh) {
                    cityAppendDrawnTriangles(draw.indices, buffer.indices, base, 0, mesh->positions.size(), drawnPosition);
                } else {
                    for (const auto index : buffer.indices) draw.indices.push_back(base + index);
                }
                draw.surfaces.push_back({static_cast<uint32_t>(firstIndex), static_cast<uint32_t>(draw.indices.size() - firstIndex),
                    material.texture, {1, 1, 1, alphaTest ? 0.5f : 0.f},
                    startMs, actor ? actor->endMs : UINT32_MAX, actor && actor->name == "Player",
                    part == VehiclePart::interior, part == VehiclePart::exterior, vehicle != nullptr, {}});
                draw.surfaces.back().materialMode = mode;
                draw.surfaces.back().material = material.state;
                if (levelObject)
                    cityLevelObjectSurfaceFlags(*draw.surfaces.back().material,
                        {vehicleObject, pooledScene, vehicleShadow.back(), vehicleCarBody.back()});
                draw.surfaces.back().primaryStreamPresent = !mesh->colors.empty();
                draw.surfaces.back().node = renderNode;
                draw.surfaces.back().additionalTextures = material.additionalTextures;
                draw.surfaces.back().textureTransforms = material.textureTransforms;
                if (actor && actor->payphoneOnly) draw.surfaces.back().payphoneActor = actorIndex;
            }
        }
        const auto count = draw.vertices.size() - firstNodeVertex;
        if (nodeRanges && count) nodeRanges->push_back({nodeIndex, firstNodeVertex, count}); // OG-511
        const bool frontWheel = node.name.compare(0, 12, "wheel_front_") == 0;
        const bool backWheel = node.name.compare(0, 11, "wheel_back_") == 0;
        if (vehicle && count && (frontWheel || backWheel)) {
            const auto begin = draw.vertices.begin() + firstNodeVertex;
            const auto limits = std::minmax_element(begin, draw.vertices.end(),
                [](const CityVertex& a, const CityVertex& b) { return a.position[2] < b.position[2]; });
            const auto radius = (limits.second->position[2] - limits.first->position[2]) / 2;
            if (radius > 0) {
                // OG-691: Vehicle::Load binds the wheel nodes +676..+688 by these four UIDs and turns them (setRotation), so a
                // wheel's mesh turns about its wheel node's origin, whatever node below carries it ("...-node1",
                // "...-node1_PIVOT"); that child cancels the translation to place its prepositioned vertices. The wheel node
                // is the one at the mesh: car_plymouth_flames.bdae hangs its right rear wheel under wheel_back_left-node
                // ("...-node2"; the same roll there, both on one axle line), and its contact and side are the right wheel's.
                Vec3 lower = begin->position, upper = begin->position;
                for (auto vertex = begin; vertex != draw.vertices.end(); ++vertex)
                    for (size_t axis = 0; axis < 3; ++axis) {
                        lower[axis] = std::min(lower[axis], vertex->position[axis]);
                        upper[axis] = std::max(upper[axis], vertex->position[axis]);
                    }
                const auto centre = scale(add(lower, upper), 0.5f);
                std::optional<size_t> wheelNode;
                Vec3 pivot{};
                float nearest = 0;
                for (size_t i = 0; i < scene.nodes.size(); ++i) {
                    if (!cityVehicleWheelNode(scene.nodes[i])) continue;
                    // A wheel node may follow the mesh node: its transform is composed here, not read from `transforms`.
                    auto origin = nodeTransform(scene.nodes[i]);
                    for (auto up = scene.nodes[i].parent; up >= 0; up = scene.nodes[up].parent)
                        origin = compose(nodeTransform(scene.nodes[up]), origin);
                    const auto offset = add(point(root, origin[3]), scale(centre, -1));
                    const auto distance = std::sqrt(dot(offset, offset));
                    if (wheelNode && distance >= nearest) continue;
                    wheelNode = i;
                    nearest = distance;
                    pivot = point(root, origin[3]);
                }
                // A wheel away from every wheel node would leave the car as it turns.
                if (!wheelNode || nearest > radius)
                    throw std::runtime_error("OG-691: the wheel mesh " + node.name + " of " + scene.path +
                                             " is at none of Vehicle::Load's four wheel nodes.");
                const auto& wheelName = scene.nodes[*wheelNode].name;
                vehicle->wheels.push_back({firstNodeVertex, count, pivot, radius, wheelName.compare(0, 12, "wheel_front_") == 0,
                                           wheelName.find("_left") != std::string::npos});
            }
        }
    }
}

// OG-379: `time` is clip-relative. The channel is the whole library track plus the clip start
// (readClipIndexed), so the clip maps time onto the track at clipStartMs + time. The original timeline
// keeps its time inside the clip (CTimelineController::update 0x2b2ad9: a one-shot clamps to the end, a
// loop wraps to start + fmodf), so a staged time outside [0, durationMs] samples the nearer clip edge.
// The search is the original's (retailAnimationKeyIndex), so any key order is well defined; for ordered
// keys it selects the key std::upper_bound did, and a clip edge between two keys interpolates across it.
// OG-386: this staged sampler is bound to no original animator, so neither original mapping can run here:
// RetailColladaAnimator::detachedTime (time % period, 0x2af422) needs a library period and an integer
// animator time, and the timeline's ctrl+4 (0x2af364) is RetailTimeline::update's integer state (float
// seconds, scale, loop, callback). The staged time is a fractional clip-relative millisecond; the clamp to
// [0, durationMs] is the timeline's one-shot bound (update 0x2b2ad9 clamps current to the end), plus the
// start, below which a timeline never runs.
std::array<float, 4> sample(const CityAnimationChannel& channel, double time, uint32_t durationMs)
{
    if (channel.keys.empty()) throw std::runtime_error("An animation channel requires keys.");
    time = double(channel.clipStartMs) + std::clamp(time, 0., double(durationMs));
    const auto index = retailAnimationKeyIndex(channel.keys, time);
    const auto& previous = channel.keys[index];
    // OG-386: the track's sampler selector, as applyValue 0x28da89 tests it (`ldr r3, [r12]; cmp r3, #0`):
    // selector 0 applies the key alone. The staged renderer has no animator mode (its flag is mode 0's).
    if (time < previous.timeMs || index + 1 == channel.keys.size() || !channel.interpolationSelector)
        return previous.value;
    const auto& following = channel.keys[index + 1];
    // An exact key applies alone (amount 0 here, which also keeps equal unordered times from 0 / 0).
    auto amount = time == previous.timeMs ? 0.f
        : static_cast<float>((time - previous.timeMs) / (double(following.timeMs) - previous.timeMs));
    // Unordered keys only (ordered ones give [0, 1)): the original's two clamps (0x28dd0c / 0x28dd1a),
    // amount < 0 gives 0, then !(amount < 1) gives 1, NaN included.
    if (amount < 0.f) amount = 0.f;
    if (!(amount < 1.f)) amount = 1.f;
    const auto& first = previous.value;
    const auto& second = following.value;
    const auto cosine = dot({first[0], first[1], first[2]}, {second[0], second[1], second[2]}) +
                        first[3] * second[3];
    const float sign = channel.transform == CityAnimationTransform::rotation && cosine < 0 ? -1.f : 1.f;
    std::array<float, 4> result{};
    for (size_t i = 0; i < result.size(); ++i) result[i] = first[i] + (sign * second[i] - first[i]) * amount;
    return result;
}

// Returns whether the channel wrote the pose rotation (sampledNodeTransform normalizes it).
bool applyAnimationChannel(CityNode& pose, const CityAnimationChannel& channel, double time, uint32_t durationMs)
{
    const auto value = sample(channel, time, durationMs);
    switch (channel.transform) {
    case CityAnimationTransform::translation: pose.translation = {value[0], value[1], value[2]}; break;
    case CityAnimationTransform::translationZ: pose.translation[2] = value[0]; break;
    case CityAnimationTransform::rotation: pose.rotation = value; return true;
    case CityAnimationTransform::scale: pose.scale = {value[0], value[1], value[2]}; break;
    }
    return false;
}

CityTerrain::VehicleFootprint measureVehicleFootprint(const CityActor& actor,
                                                      const std::vector<CityVertex>& vertices, size_t first)
{
    const float yaw = authoredPoseYaw(actor.rotationDegrees[2]) * radians;
    const Vec3 lateral{std::cos(yaw), std::sin(yaw), 0};
    const Vec3 forward{lateral[1], -lateral[0], 0};
    float minX = std::numeric_limits<float>::infinity(), maxX = -minX;
    float minY = minX, maxY = -minX;
    for (size_t i = first; i < vertices.size(); ++i) {
        const auto relative = add(vertices[i].position, scale(actor.position, -1));
        const auto x = dot(relative, lateral), y = dot(relative, forward);
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
        minY = std::min(minY, y);
        maxY = std::max(maxY, y);
    }
    if (minX >= maxX || minY >= maxY) return {};
    const auto radius = std::min(maxX - minX, maxY - minY) / 2;
    return {(minX + maxX) / 2, radius, {minY + radius, (minY + maxY) / 2, maxY - radius}};
}

const CityAnimationClip* doorClip(const CityActor& actor, size_t side, const char* name)
{
    const auto& sideClips = actor.doorClips[side];
    const auto clip = std::find_if(sideClips.begin(), sideClips.end(),
        [&](const CityAnimationClip& entry) { return entry.name == name; });
    return clip == sideClips.end() ? nullptr : &*clip;
}

// OG-595 / OG-546: a level car's door that an NPC opened: the clip the Vehicle's door timeline stands in.
std::pair<const CityAnimationClip*, double> vehicleOwnDoorFrame(const CityActor& actor, const CityVehiclePose& car)
{
    if (!car.physics) return {};
    for (const size_t side : {size_t(0), size_t(1)}) {
        const auto door = car.physics->movedDoor(side == 0);
        if (!door) continue;
        if (const auto* clip = doorClip(actor, side, door->name.c_str())) return {clip, double(door->timeMs)};
    }
    return {};
}

std::pair<const CityAnimationClip*, double> vehicleDoorFrame(const CityActor& actor, const CityVehiclePose& car,
                                                           const CityOpening& opening)
{
    if (!car.doorAction) {
        if (!car.jumpOutDoor)
            if (const auto own = vehicleOwnDoorFrame(actor, car); own.first) return own;
        // OG-608: the jump-out's door clip on the Vehicle's door timeline (elapsedMs is the scaled clip time).
        if (!car.jumpOutDoor) return {};
        const auto* clip = doorClip(actor, car.jumpOutDoor->side, "car_exit_car");
        if (!clip || car.jumpOutDoor->elapsedMs >= clip->durationMs) return {};
        return {clip, car.jumpOutDoor->elapsedMs};
    }
    const auto [side, exiting, elapsedMs, vehicleDoor] = *car.doorAction;
    const auto* first = doorClip(actor, side, exiting ? "car_exit_car" : "car_open_door");
    if (opening.vehicleCharacterClips) {
        const auto& player = (*opening.vehicleCharacterClips)[side];
        const double initialDuration = exiting ? player.exit.durationMs : player.open.durationMs;
        if (first && elapsedMs < initialDuration)
            return {first, elapsedMs * first->durationMs / initialDuration};
        if (exiting) return {};
        // OG-686: the door stays open during the pull-out (the door action stands at the open clip's end).
        const auto enterTime = elapsedMs - initialDuration;
        if (first && enterTime < player.enter.durationMs) return {first, first->durationMs};
        const auto closeTime = enterTime - player.enter.durationMs;
        const auto* close = doorClip(actor, side, "car_close_door");
        if (close && closeTime < player.close.durationMs)
            return {close, closeTime * close->durationMs / player.close.durationMs};
        return {};
    }
    if (first && elapsedMs < first->durationMs) return {first, elapsedMs};
    if (exiting) return {};
    const auto closeTime = elapsedMs - (first ? first->durationMs : 0);
    const auto* close = doorClip(actor, side, "car_close_door");
    if (close && closeTime < close->durationMs) return {close, closeTime};
    return {};
}

std::vector<Transform> animatedSkeleton(const CityScene& model, const CityAnimationClip& clip, double time,
                                       bool removeRootMotion, const std::array<float, 3>* rootPosition = nullptr)
{
    std::vector<Transform> transforms;
    transforms.reserve(model.nodes.size());
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        const auto& source = model.nodes[i];
        CityNode pose{};
        pose.translation = source.translation;
        pose.rotation = source.rotation;
        pose.scale = source.scale;
        bool rotationSampled = false;
        for (const auto& channel : clip.channels) {
            if (channel.node != i) continue;
            rotationSampled = applyAnimationChannel(pose, channel, time, clip.durationMs) || rotationSampled;
            // Movement already applies the walk cycle's net root displacement.
            if (removeRootMotion && channel.transform == CityAnimationTransform::translation &&
                source.name == "Bip01-node") {
                const auto fraction = float(time / clip.durationMs);
                // OG-379: the root at the clip's end and start (whole track), not its last and first keys
                // inside the clip.
                const auto last = sample(channel, clip.durationMs, clip.durationMs);
                const auto first = sample(channel, 0, clip.durationMs);
                for (size_t j = 0; j < 2; ++j)
                    pose.translation[j] -= (last[j] - first[j]) * fraction;
            }
        }
        // OG-614: Character::updateAnimation's root->setPosition (0x2f367a..0x2f368a) after the clip's evaluation.
        if (rootPosition && source.name == "Bip01-node") pose.translation = *rootPosition;
        const auto& parent = source.parent < 0 ? identity : transforms[source.parent];
        transforms.push_back(compose(parent, sampledNodeTransform(pose, rotationSampled)));
    }
    return transforms;
}

// The Bip01-node's local Z in a clip at `time` (Character +156, 0x2f3670..0x2f3678), or of the rest pose without a clip.
// None: the model has no such node.
std::optional<float> cityClipRootHeight(const CityScene& model, const CityAnimationClip* clip, double time)
{
    const auto root = std::find_if(model.nodes.begin(), model.nodes.end(),
                                   [](const CityNode& node) { return node.name == "Bip01-node"; });
    if (root == model.nodes.end()) return std::nullopt;
    CityNode pose{};
    pose.translation = root->translation;
    if (clip)
        for (const auto& channel : clip->channels)
            if (channel.node == static_cast<size_t>(root - model.nodes.begin()))
                applyAnimationChannel(pose, channel, time, clip->durationMs);
    return pose.translation[2];
}

// OG-696: the skeleton of an NPC's clip as Character::updateAnimation 0x2f3489 leaves it: the root goes back to its
// scene node after every evaluation (setPosition(0, 0, 0), 0x2f367a..0x2f368a, whatever +149), and only its height stays,
// as +156. The clip's horizontal travel is the body's velocity (cityNpcUpdateAnimation) and never reaches the draw.
std::vector<Transform> cityNpcClipSkeleton(const CityScene& model, const CityAnimationClip& clip, double time)
{
    const auto height = cityClipRootHeight(model, &clip, time);
    if (!height) return animatedSkeleton(model, clip, time, false);
    const std::array<float, 3> root{0, 0, *height};
    return animatedSkeleton(model, clip, time, false, &root);
}

// OG-696: OPENGANGSTAR_OG696_REPORT_DRAWN_AWAY=1 names every Character whose Bip01-node is drawn more than 50 cm (XY) from
// the position his body and shadow have, once per Character and clip and again for each further 25 cm.
bool cityOg696ReportDrawnAway()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG696_REPORT_DRAWN_AWAY");
        return value && std::string_view(value) == "1";
    }();
    return on;
}

void cityReportAway(const std::string& who, const std::string& what, const Vec3& drawn, const Vec3& position)
{
    const auto away = std::hypot(drawn[0] - position[0], drawn[1] - position[1]);
    if (!(away > 50)) return;
    static std::map<std::pair<std::string, std::string>, float> reported;
    auto& last = reported[{who, what}];
    if (last && away < last + 25) return;
    last = away;
    std::cerr << "OG-696: " << who << " is drawn " << away / 100 << " m from his body at (" << position[0] << ", "
              << position[1] << "): " << what << ".\n";
}

void cityReportDrawnRoot(const CityActor& actor, const char* path, const std::string& clip, const Transform& world,
                         const std::vector<Transform>& joints)
{
    if (!cityOg696ReportDrawnAway()) return;
    for (size_t i = 0; i < actor.model.nodes.size(); ++i)
        if (actor.model.nodes[i].name == "Bip01-node") {
            cityReportAway(actor.name, std::string(path) + " " + clip, point(world, joints.at(i)[3]), world[3]);
            return;
        }
}

void poseSkinnedMesh(const CityScene& model, const CitySkin& skin, const std::vector<Transform>& transforms,
                     const Transform& world, const CityVehiclePose* vehicle, CityVertex* vertices)
{
    const auto skinned = skinModelVertices(model, skin, transforms, vehicle);
    const auto normals = normalTransform(world);
    for (size_t i = 0; i < skinned.positions.size(); ++i) {
        auto& vertex = vertices[i];
        vertex.position = point(world, skinned.positions[i]);
        if (skinned.normals.empty()) continue;
        // The kernel's raw linear model-space normal; placed like the ordinary path
        // (inverse-transpose for lighting, the raw model-linear transform for texgen).
        vertex.normal = direction(normals, skinned.normals[i]);
        setReflectionNormal(vertex, direction(world, skinned.normals[i]), 1.f);
    }
}

std::pair<const CityAnimationClip*, double> vehicleCharacterFrame(const CityOpening& opening,
                                                                 const CityVehiclePose& vehicle)
{
    if (!opening.vehicleCharacterClips) return {};
    if (!vehicle.doorAction) {
        if (!vehicle.occupied || !opening.vehicleSeated) return {};
        const auto& seated = *opening.vehicleSeated;
        return {&seated, std::fmod(vehicle.seatedMs, seated.durationMs)};
    }
    const auto [side, exiting, ms, vehicleDoor] = *vehicle.doorAction;
    const auto& clips = (*opening.vehicleCharacterClips)[side];
    if (exiting) return {&clips.exit, ms};
    if (vehicle.driverThrow) { // OG-686: the player's own clip 26 / 28
        const auto& pull = *vehicle.driverThrow;
        return {&openingPlayer(opening).combatClips.at(pull.animation), std::min(pull.elapsedMs, pull.durationMs)};
    }
    if (ms < clips.open.durationMs) return {&clips.open, ms};
    const auto enterTime = ms - clips.open.durationMs;
    if (enterTime < clips.enter.durationMs) return {&clips.enter, enterTime};
    return {&clips.close, enterTime - clips.enter.durationMs};
}

Transform vehicleCharacterTransform(const CityActor& player, const CityActor& car,
                                    const CityVehiclePose& vehicle, const CityVehicleCharacterClips& clips,
                                    const CityAnimationClip& clip)
{
    // OG-703: seated, the player is drawn only when an NPC opens the door (driverShown): positionInVehicle(driver, true)
    // 0x2f5040 puts him in the left seat.
    const auto side = vehicle.doorAction ? vehicle.doorAction->side : 0;
    // OG-610: the door dummy's UID, Vehicle::Load's +316 / +320 string (retailVehicleDoorNodeUid; side 0 is the left).
    const auto* doorName = retailVehicleDoorNodeUid(side == 0);
    const auto door = std::find_if(car.model.nodes.begin(), car.model.nodes.end(),
        [&](const CityNode& node) { return node.name == doorName; });
    const auto carWorld = vehicleTransform(car, vehicle);
    Vec3 doorPosition{side == 0 ? 165.f : -165.f, 0, 0};
    if (door != car.model.nodes.end()) {
        doorPosition = door->translation;
        for (auto parent = door->parent; parent >= 0; parent = car.model.nodes[parent].parent)
            doorPosition = point(nodeTransform(car.model.nodes[parent]), doorPosition);
    }
    doorPosition[2] = 0;
    const auto enterYaw = side == 0 ? -90.f : 90.f;
    // OG-686: the pull-out plays where updateCarInteraction case 1 placed the player, at the door dummy.
    if (&clip == &clips.open || &clip == &clips.enter || vehicle.driverThrow)
        return placementTransform(point(carWorld, doorPosition), {}, player.scale, vehicle.yaw + enterYaw);

    const auto root = std::find_if(clips.enter.channels.begin(), clips.enter.channels.end(),
        [](const CityAnimationChannel& channel) {
            return channel.transform == CityAnimationTransform::translation && channel.target == "Bip01-node";
        });
    if (root != clips.enter.channels.end()) {
        // OG-379: the root at the enter clip's start and end (whole track).
        const auto first = sample(*root, 0, clips.enter.durationMs);
        const auto last = sample(*root, clips.enter.durationMs, clips.enter.durationMs);
        const auto orientation = placementTransform({}, {}, player.scale, enterYaw);
        doorPosition = add(doorPosition, direction(orientation, {last[0] - first[0], last[1] - first[1], 0}));
    }
    // OG-703: the close-door clip goes on from the entry clip's end: PlayerTest::switchAnim 0x303bb9 (9..12) turns nobody,
    // and the clips' Bip01 rotations join there. Seated, the scene node keeps that rotation (UpdateSceneNode 0x302685:
    // updatePosition(GetRotation())), a player placed in the car has Character::initInVehicle's (the car's and 90 degrees,
    // as the exit's rotateSceneToVehicle 0x3047b4).
    auto yaw = vehicle.yaw - 90.f;
    if (&clip == &clips.close) yaw = vehicle.yaw + enterYaw;
    else if (&clip != &clips.exit && vehicle.seatedYaw) yaw = *vehicle.seatedYaw;
    return placementTransform(point(carWorld, doorPosition), {}, player.scale, yaw);
}
}

CityParticleFrame cityParticleFrame(const CityScene& scene, size_t node, const CityAnimationClip& clip,
                                    double elapsedMs, const CityParticleFrame& parent)
{
    auto local = identity;
    for (auto index = static_cast<int32_t>(node); index >= 0; index = scene.nodes.at(index).parent) {
        const auto& source = scene.nodes.at(index);
        CityNode pose{};
        pose.translation = source.translation;
        pose.rotation = source.rotation;
        pose.scale = source.scale;
        bool rotationSampled = false;
        for (const auto& channel : clip.channels)
            if (channel.node == static_cast<size_t>(index))
                rotationSampled = applyAnimationChannel(pose, channel, elapsedMs, clip.durationMs) || rotationSampled;
        local = compose(sampledNodeTransform(pose, rotationSampled), local);
    }
    const auto world = compose({parent.axes[0], parent.axes[1], parent.axes[2], parent.origin}, local);
    return {world[3], {world[0], world[1], world[2]}};
}

CitySpawnPool::CitySpawnPool(const std::map<uint8_t, CitySpawnGroup>& groups)
{
    constexpr size_t maximumSlots = 256;
    std::array<unsigned, maximumSlots> counts{};
    for (const auto& entry : groups)
        for (const auto metatype : entry.second.metatypes)
            counts[metatype] = isCityPoliceMetatype(metatype) ? 3 : 1;
    // CreateAllSpawnInstances reserves metatype 161 even when no spawn group names it.
    counts[161] = 3;
    for (size_t metatype = 0; metatype < counts.size(); ++metatype) {
        if (slots.size() + counts[metatype] > maximumSlots)
            throw std::runtime_error("Retail spawn pool exceeds 256 slots.");
        slots.insert(slots.end(), counts[metatype], Slot{static_cast<uint8_t>(metatype)});
        pooledCounts[metatype] = counts[metatype];
    }
    pooledTotal = slots.size();
}

std::optional<size_t> CitySpawnPool::idleSlot(uint8_t metatype) const
{
    const auto slot = std::find_if(slots.begin(), slots.end(), [&](const Slot& candidate) {
        return !candidate.active && candidate.metatype == metatype;
    });
    if (slot == slots.end()) return std::nullopt;
    return static_cast<size_t>(slot - slots.begin());
}

std::optional<size_t> CitySpawnPool::acquire(uint8_t metatype)
{
    if (!pooledCounts[metatype]) return std::nullopt; // no pool entry holds one
    const auto slot = idleSlot(metatype);
    if (!slot) {
        // The pool holds more objects of the metatype (released crew NPCs, OG-537) than CityRender has idle slots to
        // draw them: the original's getSpawnObject returns one; CityRender spawns none (counted, WANTED.md "OG-537").
        ++shortfalls;
        return std::nullopt;
    }
    slots[*slot].active = true;
    --pooledCounts[metatype];
    --pooledTotal;
    if (isCityPoliceMetatype(metatype)) ++activeCops; // ++s_spawnedCops
    return slot;
}

std::optional<size_t> CitySpawnPool::acquireNew(uint8_t metatype)
{
    const auto slot = idleSlot(metatype);
    if (slot) slots[*slot].active = true;
    return slot;
}

bool CitySpawnPool::release(size_t index)
{
    if (index >= slots.size() || !slots[index].active) return false;
    auto& slot = slots[index];
    slot.active = false;
    if (pooledTotal >= poolEntries) return true; // no NULL entry: the object joins nothing, s_spawnedCops stays
    ++pooledCounts[slot.metatype];
    ++pooledTotal;
    if (isCityPoliceMetatype(slot.metatype) && activeCops) --activeCops; // `if (isCop && s_spawnedCops) --s_spawnedCops`
    return true;
}

size_t CitySpawnPool::addSlots(uint8_t metatype, size_t count)
{
    const auto first = slots.size();
    slots.insert(slots.end(), count, Slot{metatype});
    return first;
}

CitySpawnTimer::CitySpawnTimer(const CitySpawnGroup& group, uint32_t initialDraw)
    : remaining(group.spawnDelayMs(false, initialDraw))
{
}

void CitySpawnTimer::advance(uint32_t elapsedMs, const CitySpawnGroup& group, bool eligible,
                             CitySpawnPool& pool, int copLimit, bool alternateCopContext,
                             const std::function<uint32_t()>& random,
                             const std::function<void(size_t, uint8_t)>& spawn)
{
    if (remaining > 0) {
        remaining -= std::min(remaining, elapsedMs);
        return;
    }
    if (eligible) {
        const auto metatype = group.chooseForSpawn(random(), pool.spawnedCops(), copLimit, alternateCopContext);
        if (metatype) {
            const auto slot = pool.acquire(*metatype);
            if (slot) spawn(*slot, *metatype);
        }
    }
    remaining = group.spawnDelayMs(eligible, random());
}

CitySpawnScheduler::CitySpawnScheduler(const CityAssets& city, const CityNavigation& navigation,
                                       const std::function<uint32_t()>& random)
    : groups(city.spawnGroups), pool(groups)
{
    for (const auto& district : city.districts)
        for (const auto& point : district.spawnPoints)
            entries.push_back({point, CitySpawnTimer(groups.at(point.group), random()), navigation.roadFlags(point)});
}

void CitySpawnScheduler::advance(uint32_t elapsedMs, const CityBounds& query, const CityCameraPose& camera,
                                float actorHeight, std::optional<float> vehicleSpeed, CitySpawnContext context,
                                int copLimit, bool alternateCopContext, const std::function<uint32_t()>& random,
                                const Spawn& spawn)
{
    const auto traffic = context.traffic;
    for (auto& entry : entries) {
        const auto& point = entry.point;
        const auto& position = point.position;
        if (position[0] < query.minimum[0] || position[0] > query.maximum[0] ||
            position[1] < query.minimum[1] || position[1] > query.maximum[1] ||
            position[2] < query.minimum[2] || position[2] > query.maximum[2])
            continue;

        const auto& group = groups.at(point.group);
        bool eligible = false;
        if (entry.timer.remainingMs() == 0) {
            const auto centers = group.spawnCenters(camera.eye, camera.target, actorHeight, vehicleSpeed);
            context.innerCenter = centers[0];
            context.outerCenter = centers[1];
            context.traffic = traffic && entry.roadFlags ? traffic : std::nullopt;
            if (context.traffic) context.traffic->roadFlags = *entry.roadFlags;
            eligible = group.canSpawn(point, context);
        }
        entry.timer.advance(elapsedMs, group, eligible, pool, copLimit, alternateCopContext, random,
                            [&](size_t slot, uint8_t metatype) {
            if (!spawn(slot, metatype, point)) {
                pool.release(slot);
                return;
            }
            ++context.activeCounts[group.populationIndex()];
            context.nearbyObjects.push_back({position, group.objectType, 1});
        });
    }
}

CitySpawnCenters CitySpawnCenters::capture(const CityCameraPose& camera, const CityPlayerPose& player,
                                           const CityVehiclePose* vehicle)
{
    const bool driving = vehicle && vehicle->occupied;
    return {camera, driving ? vehicle->position[2] : player.position[2],
            driving ? std::optional{std::abs(vehicle->speed)} : std::nullopt};
}

std::array<float, 3> CitySpawnCenters::outerCenter(int32_t objectType) const
{
    return CitySpawnGroup{objectType, {}}.spawnCenters(camera.eye, camera.target, height, vehicleSpeed)[1];
}

bool CitySpawnCenters::despawns(int32_t objectType, const std::array<float, 3>& position) const
{
    const auto outer = outerCenter(objectType);
    const auto x = position[0] - outer[0], y = position[1] - outer[1];
    const auto z = position[2] - outer[2];
    const auto limit = objectType == 3 ? 32397042.f : 9000000.f;
    return x*x + y*y + z*z >= limit;
}

bool CitySpawnCenters::checkForDespawn(int32_t objectType, const std::array<float, 3>& position, bool playerCar,
                                       bool dead, uint32_t flags4) const
{
    if (objectType != 3 && objectType != 5)
        throw std::logic_error("OG-473: a SpawnPoint object of s_type " + std::to_string(objectType) +
                               " reached GS3DStuff::checkForDespawn 0x2dd0c1 (only 3 and 5 are modelled).");
    // 0x2dd1b0..0x2dd1ba: a car's isDead goes straight to the distance test (0x2dd1bc); a live one reaches the
    // +240 / +344 keep (unreachable here) and the PlayerTest +368 / +312 / +316 keep (0x2dd29c..0x2dd2c4).
    if (objectType == 3 && playerCar && !dead) return false;
    // OG-509: 0x2dd10e: +4 bit 0x800 (a car's Vehicle::Update fade to alpha 0 after its explosion) despawns at once.
    if (flags4 & 0x800u) return true;
    return despawns(objectType, position);
}

std::vector<size_t> walkCityListZero(std::vector<CityListZeroObject> objects, const CitySpawnWalkHooks& hooks,
                                     const std::function<void(const CityListZeroObject&)>& updateNpc)
{
    // GameObjectList::Add 0x314b0c appends: list 0 runs in Add order (equal sequences keep the caller's order).
    std::stable_sort(objects.begin(), objects.end(),
                     [](const CityListZeroObject& a, const CityListZeroObject& b) { return a.added < b.added; });
    std::vector<size_t> vehicles; // s_vehicles (GOT +0x6a38), cleared before the pass (0x2e084e..0x2e085a)
    for (const auto& object : objects) {
        if (object.kind != CityListZeroObject::Kind::spawnSlot) {
            updateNpc(object);                      // 0x2e0b44: NPC::Update(elapsed)
            continue;
        }
        const auto slot = object.index;
        if (!hooks.occupied(slot)) continue;
        if (hooks.despawn(slot)) continue;          // 0x2e0880: GameObjectManager::despawn hands over the next object
        if (!hooks.nodeVisible(slot)) continue;     // 0x2e0b1a..0x2e0b2a: +0x10 null or vt+0x48 false
        if (hooks.objectType(slot) == 3) vehicles.push_back(slot); // 0x2e0b38 / 0x2e0b5c
        else hooks.update(slot);                    // 0x2e0b44: vt+0x6c Update(elapsed)
    }
    return vehicles;
}

bool cityListZeroObjectSpawned(const CityListZeroObject& object)
{
    return object.kind == CityListZeroObject::Kind::spawnSlot; // LevelObject::OnSpawn 0x317818: +4 |= 0x81
}

std::vector<CityListZeroObject> cityFailureDespawnObjects(std::vector<CityListZeroObject> objects)
{
    // GameObjectList::Add 0x314b0c appends: list 0 runs in Add order (equal sequences keep the caller's order).
    std::stable_sort(objects.begin(), objects.end(),
                     [](const CityListZeroObject& a, const CityListZeroObject& b) { return a.added < b.added; });
    std::vector<CityListZeroObject> despawned;
    for (const auto& object : objects)
        if (cityListZeroObjectSpawned(object)) despawned.push_back(object); // 0x2e2290 lsls #0x18; 0x2e2296 despawn
    return despawned;
}

std::vector<size_t> walkCitySpawnObjects(size_t slots, const CitySpawnWalkHooks& hooks)
{
    std::vector<CityListZeroObject> objects;
    for (size_t slot = 0; slot < slots; ++slot) objects.push_back({slot, CityListZeroObject::Kind::spawnSlot, slot});
    return walkCityListZero(std::move(objects), hooks, [](const CityListZeroObject&) {
        throw std::logic_error("OG-480: walkCitySpawnObjects has no NPC.");
    });
}

CityMaterialMode citySurfaceMaterialMode(const CityMaterial& material, bool placedCity)
{
    const std::string_view texture = material.texture;
    const auto name = texture.substr(texture.find_last_of("/\\") + 1);
    if (placedCity && (name == "props_alpha.tga" || name == "props_alpha_01.tga"))
        return CityMaterialMode::alphaReference;
    return material.mode;
}

bool cityTransparentSurfaceBefore(const CitySurface& first, const CitySurface& second,
                                  const std::array<float, 3>& cameraEye)
{
    if (!first.node || !second.node) throw std::runtime_error("Missing transparent scene-node sorting metadata.");
    if (first.node->renderingLayer != second.node->renderingLayer)
        return first.node->renderingLayer > second.node->renderingLayer;
    const auto distance = [&](const auto& node) {
        const auto offset = add(node.origin, scale(cameraEye, -1));
        return dot(offset, offset) + node.cameraOffset;
    };
    const auto a = distance(*first.node), b = distance(*second.node);
    if (a != b) return a > b;
    // Preserve the recoverable mode portion of SMaterial::updateHashValue().
    const auto modeHash = [](CityMaterialMode mode) {
        const auto value = static_cast<uint32_t>(mode);
        return (value + 13 * (value & 15)) << 28;
    };
    const auto firstMode = modeHash(first.materialMode), secondMode = modeHash(second.materialMode);
    // Use signed numeric order rather than wrapping subtraction: prefixes for
    // 13 and 25 differ by INT32_MIN, making the original predicate true in both
    // directions and therefore invalid for a C++ strict-weak ordering.
    if (firstMode != secondMode) return (firstMode ^ 0x80000000u) < (secondMode ^ 0x80000000u);
    // ARM texture-address hashing cannot survive a native resource allocator. Use
    // resolved resource identities for that part of exact-distance material ties.
    if (first.texture != second.texture) return first.texture < second.texture;
    if (first.additionalTextures != second.additionalTextures) return first.additionalTextures < second.additionalTextures;
    if (first.tintAndCutoff != second.tintAndCutoff) return first.tintAndCutoff < second.tintAndCutoff;
    const auto color = [](const CitySurface& surface) {
        return surface.material ? retailMaterialRgba(surface.material->diffuse) : std::array<float, 4>{1, 1, 1, 1};
    };
    return color(first) < color(second);
}

namespace {
// One spawn object's mesh (an ambient NPC or a SpawnPoint car) appended to the draw data.
CitySpawnMesh appendCitySpawnMesh(CityDrawData& draw, const CityAssets& city, const std::shared_ptr<const CityActor>& actor)
{
    const auto firstVertex = draw.vertices.size(), firstSurface = draw.surfaces.size();
    const auto firstSkin = draw.skins.size();
    // OG-238: an ambient NPC; NPC::grabSceneNode 0x2fd949 runs LevelObject::grabSceneNode.
    std::vector<CitySpawnNodeRange> nodeRanges;
    appendScene(draw, city, actor->model, identity, 0, actor.get(), 0, nullptr, nullptr, false, false, true,
                actor->fightIdle ? nullptr : &nodeRanges, actor->fightIdle.has_value());
    if (draw.surfaces.size() == firstSurface)
        throw std::runtime_error("Missing spawn geometry for " + actor->name);
    if (!actor->fightIdle) {
        // OG-546: a body skin's vertex without influences (the Limo's 96) is nonfinite once the skinning is on, and its
        // triangles are not drawn (cityAppendDrawnTriangles' rule); poseCitySpawnMesh collapses them, so none may
        // share a triangle with a finite vertex.
        for (auto skin = draw.skins.begin() + firstSkin; skin != draw.skins.end(); ++skin) {
            const auto rest = skinModelVertices(actor->model, actor->skins[skin->skin], restSkeleton(actor->model), nullptr);
            const auto end = skin->firstVertex + rest.positions.size();
            for (size_t i = firstSurface; i < draw.surfaces.size(); ++i) {
                const auto& surface = draw.surfaces[i];
                for (size_t k = surface.firstIndex; k < surface.firstIndex + surface.indexCount; k += 3) {
                    int inRange = 0, finite = 0;
                    for (size_t corner = 0; corner < 3; ++corner) {
                        const auto vertex = draw.indices.at(k + corner);
                        if (vertex < skin->firstVertex || vertex >= end) continue;
                        ++inRange;
                        finite += finitePosition(rest.positions[vertex - skin->firstVertex]);
                    }
                    if (inRange && finite && finite != inRange)
                        throw std::runtime_error("OG-546: a door skin triangle of " + actor->name +
                                                 " joins vertices with and without influences.");
                }
            }
        }
        // OG-546: the surfaces of the Vehicle's +328 interior-node and +692 car_body-node (appendScene's level car parts).
        const auto& nodes = actor->model.nodes;
        for (const auto& range : nodeRanges) {
            auto index = static_cast<int32_t>(range.node);
            while (index >= 0 && nodes[index].name != "interior-node" && nodes[index].name != "car_body-node")
                index = nodes[index].parent;
            if (index < 0) continue;
            for (size_t i = firstSurface; i < draw.surfaces.size(); ++i) {
                auto& surface = draw.surfaces[i];
                if (!surface.indexCount) continue;
                const auto vertex = draw.indices.at(surface.firstIndex);
                if (vertex < range.firstVertex || vertex >= range.firstVertex + range.vertexCount) continue;
                (nodes[index].name == "interior-node" ? surface.vehicleInterior : surface.vehicleExterior) = true;
            }
        }
    }
    CitySpawnMesh mesh{firstVertex, firstSurface,
        draw.surfaces.size() - firstSurface, actor,
        {draw.vertices.begin() + firstVertex, draw.vertices.end()},
        {draw.skins.begin() + firstSkin, draw.skins.end()}};
    draw.skins.resize(firstSkin);
    std::set<CitySurfaceNode*> nodes;
    for (size_t i = firstSurface; i < draw.surfaces.size(); ++i) {
        const auto& node = draw.surfaces[i].node;
        if (node && nodes.insert(node.get()).second) mesh.nodes.push_back({node, node->origin});
    }
    if (actor->fightIdle && mesh.skins.empty())
        throw std::runtime_error("Missing ambient skin geometry for " + actor->name);
    for (auto& skin : mesh.skins) skin.firstVertex -= static_cast<uint32_t>(firstVertex);
    for (auto& range : nodeRanges) range.firstVertex -= firstVertex; // OG-511: a car's node ranges
    mesh.nodeRanges = std::move(nodeRanges);
    if (!actor->fightIdle) {
        mesh.footprint = measureVehicleFootprint(*actor, draw.vertices, firstVertex);
        mesh.footprint.lateralCenter *= actor->scale[0];
        mesh.footprint.radius *= std::abs(actor->scale[0]);
        for (auto& center : mesh.footprint.longitudinalCenters) center *= actor->scale[1];
    }
    return mesh;
}
} // namespace

CityAnimationClip cityCharacterClip(const CityAnimationLibrary& library, const CityScene& model, int32_t id,
                                    const char* name)
{
    if (id < 0 || static_cast<size_t>(id) >= library.clips.size() ||
        _stricmp(library.clips[static_cast<size_t>(id)].name.c_str(), name) != 0)
        throw std::runtime_error("Retail anim_ingame clip " + std::to_string(id) + " is not " + name);
    auto clip = cutRetailAnimationClip(library, &model, static_cast<uint32_t>(id), name, false);
    clip.channels.erase(std::remove_if(clip.channels.begin(), clip.channels.end(),
                                       [](const CityAnimationChannel& channel) {
                                           switch (channel.transform) {
                                           case CityAnimationTransform::translation:
                                           case CityAnimationTransform::translationZ:
                                           case CityAnimationTransform::rotation:
                                           case CityAnimationTransform::scale: return false;
                                           default: return true;
                                           }
                                       }),
                        clip.channels.end());
    if (clip.channels.empty()) throw std::runtime_error(std::string("No matching animation tracks for ") + name);
    return clip;
}

namespace {
// OG-686: any SpawnPoint NPC metatype may be a car's driver (GameObjectManager::spawnNPC 0x316215's table).
void addCityDriverClips(CityActor& actor, CityAnimationLibraries& libraries)
{
    if (!actor.fightIdle) return; // a car
    const auto& library = *libraries.require(retailActorAnimationResource);
    for (const auto& [id, name] : cityDriverClipNames)
        if (!actor.combatClips.count(id)) actor.combatClips.emplace(id, cityCharacterClip(library, actor.model, id, name));
}
} // namespace

void addCityPullOutClips(CityOpening& opening, CityAnimationLibraries& libraries)
{
    const auto& library = *libraries.require(retailActorAnimationResource);
    for (auto& actor : opening.actors) {
        if (actor.combatClips.empty()) continue; // no Character of the melee AI
        for (const auto& [id, name] : cityDriverClipNames)
            if (!actor.combatClips.count(id)) actor.combatClips.emplace(id, cityCharacterClip(library, actor.model, id, name));
    }
}

std::vector<CitySpawnMesh> appendCitySpawnMeshes(CityDrawData& draw, const CityAssets& city,
                                                const CitySpawnPool& pool, FileSystemBase& assets,
                                                CityAnimationLibraries& libraries)
{
    auto definitions = loadCitySpawnActors(assets, city, libraries);
    std::map<uint8_t, std::shared_ptr<const CityActor>> actors;
    std::vector<CitySpawnMesh> meshes;
    meshes.reserve(pool.capacity());
    for (size_t slot = 0; slot < pool.capacity(); ++slot) {
        const auto id = pool.metatype(slot);
        auto [entry, inserted] = actors.try_emplace(id);
        if (inserted) {
            addCityDriverClips(definitions.at(id), libraries); // OG-686
            // OG-546: a car's body skin (+324), which its open doors re-skin (Vehicle::enableSkinning 0x309171).
            if (auto& car = definitions.at(id); !car.fightIdle) car.skins = loadCityActorSkins(car.model);
            entry->second = std::make_shared<CityActor>(std::move(definitions.at(id)));
        }
        meshes.push_back(appendCitySpawnMesh(draw, city, entry->second));
    }
    return meshes;
}

void appendCityDriverMeshes(CityDrawData& draw, const CityAssets& city, std::vector<CitySpawnMesh>& meshes,
                            uint8_t metatype, size_t count, FileSystemBase& assets, CityAnimationLibraries& libraries)
{
    // loadCitySpawnActors reads the metatypes and the spawn metatypes only: here the one metatype.
    CityAssets one;
    one.metatypes = city.metatypes;
    one.spawnMetatypes.emplace(metatype, readCityGameObjectBasic(city.metatypes.records.at(metatype)));
    auto actors = loadCitySpawnActors(assets, one, libraries);
    addCityDriverClips(actors.at(metatype), libraries);
    const auto actor = std::make_shared<const CityActor>(std::move(actors.at(metatype)));
    for (size_t i = 0; i < count; ++i) meshes.push_back(appendCitySpawnMesh(draw, city, actor));
}

void appendCitySpawnMeshCopies(CityDrawData& draw, const CityAssets& city, const CitySpawnPool& pool,
                               std::vector<CitySpawnMesh>& meshes, uint8_t metatype, size_t count)
{
    std::shared_ptr<const CityActor> actor;
    for (size_t slot = 0; slot < pool.capacity() && slot < meshes.size() && !actor; ++slot)
        if (pool.metatype(slot) == metatype) actor = meshes[slot].actor;
    if (!actor) throw std::logic_error("OG-537: no SpawnPoint pool slot of metatype " + std::to_string(metatype) + ".");
    for (size_t i = 0; i < count; ++i) meshes.push_back(appendCitySpawnMesh(draw, city, actor));
}

void cityCollapseVertexRange(CityVertex* first, size_t count)
{
    for (size_t i = 1; i < count; ++i) first[i].position = first[0].position;
}

std::optional<float> cityVehiclePoolNodeTime(const CityVehiclePhysics::EffectNode& words, uint32_t& jumps,
                                             float& timelineMs, float ms)
{
    if (!words.visible) return std::nullopt;
    if (words.jumps != jumps) {
        jumps = words.jumps;
        timelineMs = static_cast<float>(words.timelineMs);
    }
    timelineMs = std::clamp(timelineMs + ms * words.timelineScale, static_cast<float>(words.timelineStartMs),
                            static_cast<float>(words.timelineEndMs));
    return timelineMs - static_cast<float>(words.timelineStartMs);
}

CityMaterialMode cityVehiclePoolNodeMode(int32_t type)
{
    const auto mode = static_cast<CityMaterialMode>(type);
    if (mode != CityMaterialMode::additive && mode != CityMaterialMode::textureVertexAlpha)
        throw std::logic_error("OG-511: a Vehicle pool node with a material type other than 13 or 25 (its grab's).");
    return cityParticleMaterialMode(mode);
}

namespace {

// OG-511: each model node's model-space matrix in the car's Vehicle scene (the animator's relative where it wrote one,
// else the authored one, composed down from the scene root as updateAbsolutePosition does), and whether it is hidden
// (its own flag or an ancestor's off; under a wheel node once the wheels are hidden).
struct CitySpawnCarNodes {
    std::vector<Transform> live;
    std::vector<bool> hidden;
};

CitySpawnCarNodes citySpawnCarNodes(const CityScene& model, const CitySpawnCarScene& car)
{
    if (car.relative.size() != model.nodes.size() || car.visible.size() != model.nodes.size())
        throw std::logic_error("OG-511: a SpawnPoint car scene that does not match its model's nodes.");
    CitySpawnCarNodes nodes;
    nodes.live.reserve(model.nodes.size());
    nodes.hidden.reserve(model.nodes.size());
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        const auto& node = model.nodes[i];
        const auto local = car.relative[i] ? affine(*car.relative[i]) : nodeTransform(node);
        nodes.live.push_back(compose(node.parent < 0 ? identity : nodes.live.at(node.parent), local));
        const bool parentHidden = node.parent >= 0 && nodes.hidden.at(node.parent);
        nodes.hidden.push_back(parentHidden || !car.visible[i] || (car.wheelsHidden && cityVehicleWheelNode(node)));
    }
    return nodes;
}

} // namespace

std::optional<CitySpawnCarScene> citySpawnCarScene(const CitySpawnMesh& mesh, const CityVehiclePhysics& body)
{
    const auto& effects = body.effects();
    if (!effects.explosionAnimation && !effects.wheelsHidden && !effects.skinning) return std::nullopt;
    const auto& model = mesh.actor->model;
    CitySpawnCarScene car;
    car.relative.reserve(model.nodes.size());
    car.visible.reserve(model.nodes.size());
    for (const auto& node : model.nodes) {
        const auto words = body.explosionSceneNode(node.name);
        car.relative.push_back(words ? std::optional<std::array<float, 16>>(words->relative) : std::nullopt);
        car.visible.push_back(!words || words->visible);
    }
    car.wheelsHidden = effects.wheelsHidden;
    car.skinning = effects.skinning;
    return car;
}

bool citySpawnCarDoorsShown(const CityVehiclePhysics* body, bool exploded)
{
    return exploded || (body && body->effects().interiorShown);
}

bool citySpawnCarSurfaceCulled(const CitySurface& surface, const CityVehiclePhysics* body, bool exploded)
{
    return surface.vehicleExterior && !exploded && (!body || body->effects().backfaceCulling);
}

std::optional<CityParticleFrame> citySpawnSmokeFrame(const CitySpawnMesh& mesh, const std::array<float, 3>& position,
                                                     const std::array<float, 3>& rotation, const CitySpawnCarScene* car)
{
    const auto& model = mesh.actor->model;
    const auto marker = std::find_if(model.nodes.begin(), model.nodes.end(),
                                     [](const CityNode& node) { return node.name == "dummy_p_smoke_00-node"; });
    if (marker == model.nodes.end()) return std::nullopt;
    const auto index = static_cast<size_t>(marker - model.nodes.begin());
    const auto anchor = car ? citySpawnCarNodes(model, *car).live.at(index) : restSkeleton(model).at(index);
    const auto frame = compose(placementTransform(position, rotation, mesh.actor->scale, rotation[2]), anchor);
    return CityParticleFrame{frame[3], {frame[0], frame[1], frame[2]}};
}

CityAnimationClip readCityCopLightsClip(CityAnimationLibraries& libraries, const CityScene& scene)
{
    auto clip = readCityParticleClip(libraries, scene);
    if (!clip.source) throw std::runtime_error("OG-531: cop_lights.bdae's clip has no source range.");
    for (const auto& track : libraries.require(scene.path)->tracks) {
        if (track.transform != CityAnimationTransform::visibility) continue;
        const auto node = std::find_if(scene.nodes.begin(), scene.nodes.end(),
                                       [&](const CityNode& entry) { return entry.name == track.target; });
        if (node == scene.nodes.end())
            throw std::runtime_error("OG-531: cop_lights.bdae's visibility track " + track.target + " names no node.");
        clip.channels.push_back(CityAnimationChannel{static_cast<size_t>(node - scene.nodes.begin()), track.transform,
                                                     track.keys, track.target, clip.source->startMs,
                                                     track.interpolationSelector});
    }
    return clip;
}

CityCopLights appendCityCopLights(CityDrawData& draw, const CityAssets& city, const CityScene& scene)
{
    CityCopLights lights;
    lights.firstSurface = draw.surfaces.size();
    appendScene(draw, city, scene, identity, 0, nullptr, 0, nullptr, &lights.meshes);
    lights.surfaceCount = draw.surfaces.size() - lights.firstSurface;
    if (!lights.surfaceCount || lights.meshes.empty())
        throw std::runtime_error("OG-531: the cop_lights pool scene " + scene.path + " has no mesh.");
    for (size_t i = lights.firstSurface; i < draw.surfaces.size(); ++i) {
        auto& material = draw.surfaces[i].material;
        if (!material) throw std::logic_error("OG-531: a cop_lights surface without its material state.");
        cityVehicleEffectChildFlags(*material, CityVehicleEffectChild::siren, {}); // grabSceneNode's 0x31069a
    }
    return lights;
}

bool cityCarHasCopLightsMount(const CityScene& model)
{
    return std::any_of(model.nodes.begin(), model.nodes.end(),
                       [](const CityNode& node) { return node.name == "cop_lights-node"; });
}

std::optional<float> cityVehicleSirenTime(const CityVehiclePhysics::Effects& effects, uint32_t& jumps, float& timelineMs,
                                          float ms)
{
    const auto& words = effects.siren;
    if (!effects.hasSirenNode || !words.visible) return std::nullopt;
    if (words.jumps != jumps) {
        jumps = words.jumps;
        timelineMs = static_cast<float>(words.timelineMs);
    }
    const auto start = static_cast<float>(words.timelineStartMs), end = static_cast<float>(words.timelineEndMs);
    timelineMs += ms * words.timelineScale;
    if (timelineMs > end) {
        const float span = end - start;
        timelineMs = effects.sirenLooping ? start + (span != 0.f ? std::fmod(timelineMs - end, span) : 0.f) : end;
    }
    return timelineMs - start;
}

void poseCityCopLights(const CitySpawnMesh& mesh, const std::array<float, 3>& position,
                       const std::array<float, 3>& rotation, const CitySpawnCarScene* car, const CityScene& scene,
                       const CityAnimationClip& clip, const CityCopLights& lights, float timeMs, CityVertex* vertices)
{
    const auto& model = mesh.actor->model;
    const auto marker = std::find_if(model.nodes.begin(), model.nodes.end(),
                                     [](const CityNode& node) { return node.name == "cop_lights-node"; });
    if (marker == model.nodes.end()) throw std::logic_error("OG-531: cop_lights posed on a car without cop_lights-node.");
    const auto index = static_cast<size_t>(marker - model.nodes.begin());
    const auto anchor = car ? citySpawnCarNodes(model, *car).live.at(index) : restSkeleton(model).at(index);
    const auto world = compose(placementTransform(position, rotation, mesh.actor->scale, rotation[2]), anchor);
    const double time = std::max(0.f, timeMs);
    std::vector<Transform> transforms;
    std::vector<bool> visible;
    transforms.reserve(scene.nodes.size());
    visible.reserve(scene.nodes.size());
    for (size_t i = 0; i < scene.nodes.size(); ++i) {
        const auto& node = scene.nodes[i];
        CityNode pose{};
        pose.translation = node.translation;
        pose.rotation = node.rotation;
        pose.scale = node.scale;
        bool rotationSampled = false, shown = true;
        for (const auto& channel : clip.channels) {
            if (channel.node != i) continue;
            if (channel.transform == CityAnimationTransform::visibility) {
                // CVisibility as RetailColladaAnimator::applyAt applies it: key k, visible while its value is >= 1.
                if (channel.keys.empty()) throw std::runtime_error("OG-531: an empty cop_lights visibility track.");
                const double at = double(channel.clipStartMs) + std::clamp(time, 0., double(clip.durationMs));
                shown = channel.keys[retailAnimationKeyIndex(channel.keys, at)].value[0] >= 1.0f;
                continue;
            }
            rotationSampled = applyAnimationChannel(pose, channel, time, clip.durationMs) || rotationSampled;
        }
        const bool parentShown = node.parent < 0 || visible.at(node.parent);
        const auto& parent = node.parent >= 0 ? transforms.at(node.parent) : world;
        transforms.push_back(compose(parent, sampledNodeTransform(pose, rotationSampled)));
        visible.push_back(parentShown && shown);
    }
    for (const auto& part : lights.meshes) {
        auto* first = vertices + part.firstVertex;
        if (!visible.at(part.node)) {
            cityCollapseVertexRange(first, part.positions.size());
            continue;
        }
        const auto& transform = transforms.at(part.node);
        if (part.renderNode) part.renderNode->origin = transform[3];
        const auto normals = normalTransform(transform);
        for (size_t i = 0; i < part.positions.size(); ++i) {
            auto& vertex = first[i];
            vertex.position = point(transform, part.positions[i]);
            if (!part.normals.empty()) {
                vertex.normal = direction(normals, part.normals[i]);
                setReflectionNormal(vertex, direction(transform, part.normals[i]), vertex.reflectionNormal[3]);
            }
        }
    }
}

void poseCitySpawnMesh(const CitySpawnMesh& mesh, const std::array<float, 3>& position,
                       const std::array<float, 3>& rotation, double elapsedMs, CityVertex* target, bool walking,
                       std::pair<const CityAnimationClip*, double> clip, const CitySpawnCarScene* car)
{
    const auto& actor = *mesh.actor;
    const auto transform = placementTransform(position, rotation, actor.scale, rotation[2]);
    const auto normals = normalTransform(transform);
    for (const auto& placement : mesh.nodes)
        placement.node->origin = point(transform, placement.sourceOrigin);
    for (size_t i = 0; i < mesh.source.size(); ++i) {
        const auto& vertex = mesh.source[i];
        target[i] = vertex;
        target[i].position = point(transform, vertex.position);
        target[i].normal = direction(normals, vertex.normal);
        setReflectionNormal(target[i], reflectionDirection(transform, vertex.reflectionNormal), vertex.reflectionNormal[3]);
    }
    if (car) {
        // OG-511: the car's Vehicle scene. A rigid node's vertices move by its live matrix over its authored one (the
        // mesh's vertices are model space: appendScene's identity root), the skins re-skin over the live joints, and a
        // hidden node's vertices draw nothing.
        if (actor.fightIdle) throw std::logic_error("OG-511: a Vehicle scene over a pedestrian's mesh.");
        const auto nodes = citySpawnCarNodes(actor.model, *car);
        const auto rest = restSkeleton(actor.model);
        for (const auto& range : mesh.nodeRanges) {
            const auto inverse = inverseTransform(rest.at(range.node));
            if (!inverse) throw std::runtime_error("OG-511: a SpawnPoint car node without an inverse transform.");
            const auto moved = compose(transform, compose(nodes.live.at(range.node), *inverse));
            const auto movedNormals = normalTransform(moved);
            for (size_t i = range.firstVertex; i < range.firstVertex + range.vertexCount; ++i) {
                const auto& vertex = mesh.source.at(i);
                target[i].position = point(moved, vertex.position);
                target[i].normal = direction(movedNormals, vertex.normal);
                setReflectionNormal(target[i], reflectionDirection(moved, vertex.reflectionNormal), vertex.reflectionNormal[3]);
            }
        }
        for (const auto& range : mesh.skins) {
            if (!car->skinning) break; // OG-546: Vehicle::enableSkinning 0x309171 off: the rigid mesh above
            if (range.node) range.node->origin = point(transform, nodes.live.at(range.nodeIndex)[3]);
            poseSkinnedMesh(actor.model, actor.skins[range.skin], nodes.live, transform, nullptr, target + range.firstVertex);
            // OG-546: a vertex without influences draws nothing (appendCitySpawnMesh checked its triangles).
            const auto* const first = target + range.firstVertex;
            for (size_t i = 0; i < skinSourceMesh(actor.model, actor.skins[range.skin]).positions.size(); ++i)
                if (auto& vertex = target[range.firstVertex + i]; !finitePosition(vertex.position)) {
                    vertex.position = transform[3];
                    vertex.normal = {0, 0, 1};
                    setReflectionNormal(vertex, {0, 0, 1}, first->reflectionNormal[3]);
                }
        }
        for (const auto& range : mesh.nodeRanges)
            if (nodes.hidden.at(range.node)) cityCollapseVertexRange(target + range.firstVertex, range.vertexCount);
        return;
    }
    if (!actor.fightIdle) return;
    // OG-489: NPC::Update's own clip (cityPedestrianClip) at its time, else the stand-in's walk or idle.
    const auto transforms = clip.first ? cityNpcClipSkeleton(actor.model, *clip.first, clip.second)
        : animatedSkeleton(actor.model, walking ? *actor.pursuitWalk : *actor.fightIdle,
                           std::fmod(elapsedMs, (walking ? *actor.pursuitWalk : *actor.fightIdle).durationMs), walking);
    cityReportDrawnRoot(actor, "pedestrian", clip.first ? clip.first->name : walking ? "walk" : "idle", transform, transforms);
    for (const auto& range : mesh.skins) {
        if (range.node) range.node->origin = point(transform, transforms.at(range.nodeIndex)[3]);
        poseSkinnedMesh(actor.model, actor.skins[range.skin], transforms, transform, nullptr,
                        target + range.firstVertex);
    }
}

std::array<float, 16> citySpawnRootMatrix(const CitySpawnMesh& mesh, const std::array<float, 3>& position,
                                          const std::array<float, 3>& rotation)
{
    return sceneMatrix(placementTransform(position, rotation, mesh.actor->scale, rotation[2]));
}

CityFrustum cityFrustum(const CityCameraMatrix& camera)
{
    const auto plane = [&](size_t axis, float sign) {
        auto result = camera[3];
        for (size_t i = 0; i < result.size(); ++i) result[i] += sign * camera[axis][i];
        return result;
    };
    // Vulkan clips X and Y to [-W, W] and Z to [0, W].
    return {plane(0, 1), plane(0, -1), plane(1, 1), plane(1, -1), camera[2], plane(2, -1)};
}

bool cityBoundsVisible(const CityBounds& bounds, const CityFrustum& frustum)
{
    for (const auto& plane : frustum) {
        auto distance = plane[3];
        for (size_t i = 0; i < 3; ++i) {
            const auto extent = plane[i] >= 0 ? bounds.maximum[i] : bounds.minimum[i];
            distance += plane[i] * extent;
        }
        if (distance < 0) return false;
    }
    return true;
}

CityDrawData prepareCityActorModel(const CityAssets& city, const CityActor& actor, bool vehicle)
{
    // OG-185: appendScene already writes every skin's rest-pose software-skinned stream (the
    // same skinModelVertices poseCityActors uses), so no separate posing pass is needed.
    CityDrawData draw;
    appendScene(draw, city, actor.model, identity, 0, &actor, 0, vehicle ? &draw : nullptr);
    return draw;
}

CityDrawData prepareCityView(const CityAssets& city, const CityOpening& opening)
{
    CityDrawData draw;
    size_t openingFirstIndex = 0, openingEndIndex = 0;
    size_t openingFirstSurface = 0, openingEndSurface = 0;
    for (size_t i = 0; i < city.districts.size(); ++i) {
        const auto firstIndex = draw.indices.size();
        const auto firstSurface = draw.surfaces.size();
        appendScene(draw, city, city.districts[i].scene, identity, 0, nullptr, 0, nullptr, nullptr,
                    true, true);
        if (i == opening.district) {
            openingFirstIndex = firstIndex;
            openingEndIndex = draw.indices.size();
            openingFirstSurface = firstSurface;
            openingEndSurface = draw.surfaces.size();
        }
    }
    if (openingFirstIndex == openingEndIndex)
        throw std::runtime_error("The retail opening district has no triangles.");
    draw.districtSurfaceCount = draw.surfaces.size();
    for (auto& surface : draw.surfaces) {
        if (surface.bounds) continue;
        const auto first = draw.vertices[draw.indices[surface.firstIndex]].position;
        CityBounds bounds{first, first};
        for (size_t i = 1; i < surface.indexCount; ++i) {
            const auto& point = draw.vertices[draw.indices[surface.firstIndex + i]].position;
            for (size_t axis = 0; axis < point.size(); ++axis) {
                bounds.minimum[axis] = std::min(bounds.minimum[axis], point[axis]);
                bounds.maximum[axis] = std::max(bounds.maximum[axis], point[axis]);
            }
        }
        surface.bounds = bounds;
    }
    if (opening.followCameraMs) {
        for (size_t surfaceIndex = openingFirstSurface; surfaceIndex < openingEndSurface; ++surfaceIndex) {
            const auto& surface = draw.surfaces[surfaceIndex];
            for (size_t i = surface.firstIndex; i < size_t(surface.firstIndex) + surface.indexCount; i += 3) {
                const auto& a = draw.vertices[draw.indices[i]].position;
                const auto& b = draw.vertices[draw.indices[i+1]].position;
                const auto& c = draw.vertices[draw.indices[i+2]].position;
                const auto normal = cross(add(b, scale(a, -1)), add(c, scale(a, -1)));
                if (std::max({a[2], b[2], c[2]}) - std::min({a[2], b[2], c[2]}) >= 45 &&
                    std::abs(normal[2]) < std::hypot(normal[0], normal[1]) * 0.5f)
                    draw.terrain.walls.push_back({a, b, c});
            }
        }
    }
    for (size_t i = 0; i < opening.actors.size(); ++i) {
        const auto& actor = opening.actors[i];
        const auto first = static_cast<uint32_t>(draw.vertices.size());
        const auto* nextMission = opening.payphone && opening.payphone->postFight.nextCheckpoint
            ? &*opening.payphone->postFight.nextCheckpoint : nullptr;
        const bool nextVehicle = actor.payphoneOnly && nextMission && actor.name == nextMission->targetVehicle;
        const bool postBasketballVehicle = nextMission && actor.name == nextMission->postBasketballVehicle;
        const bool van = actor.payphoneOnly && nextMission && actor.name == "aVan_00";
        const bool lincoln = actor.payphoneOnly && nextMission && actor.name == "aLincoln_00";
        const bool pickup = actor.payphoneOnly && nextMission && actor.name == "aPickup_00";
        const bool raceRival = actor.payphoneOnly && nextMission && actor.name == nextMission->script33Rival;
        const bool cooper = actor.payphoneOnly && nextMission && !nextMission->locoCooperIntro.vehicleDrives.empty() &&
            actor.name == nextMission->locoCooperIntro.vehicleDrives.front().actor;
        CityVehicleGeometry* vehicle = opening.vehicleActor == i ? &draw :
            nextVehicle ? &draw.nextVehicleGeometry.emplace() : cooper ? &draw.cooperGeometry.emplace() :
            postBasketballVehicle ? &draw.postBasketballVehicleGeometry.emplace() :
            van ? &draw.vanGeometry.emplace() : lincoln ? &draw.lincolnGeometry.emplace() :
            raceRival ? &draw.raceRivalGeometry.emplace() : pickup ? &draw.pickupGeometry.emplace() : nullptr;
        if (cooper) draw.cooperActor = i;
        if (raceRival) draw.raceRivalActor = i;
        // OG-238: a placed LevelObject (Character / Vehicle): LevelObject::Load / grabSceneNode flag 16.
        appendScene(draw, city, actor.model, actorTransform(actor), actor.startMs, &actor, i, vehicle,
                    nullptr, false, false, true);
        if (vehicle) {
            vehicle->vehicleFirstVertex = first;
            vehicle->vehicleVertexCount = static_cast<uint32_t>(draw.vertices.size()) - first;
            const auto footprint = measureVehicleFootprint(actor, draw.vertices, first);
            if (nextVehicle) draw.nextVehicleFootprint = footprint;
            else if (postBasketballVehicle) draw.postBasketballVehicleFootprint = footprint;
            else if (cooper) draw.cooperFootprint = footprint;
            else if (van) draw.vanFootprint = footprint;
            else if (lincoln) draw.lincolnFootprint = footprint;
            else if (pickup) draw.pickupFootprint = footprint;
            else if (!raceRival) draw.terrain.vehicleFootprint = footprint;
            for (auto& wheel : vehicle->wheels) wheel.firstVertex -= first;
            for (auto& morph : vehicle->vehicleMorphs) morph.firstVertex -= first;
        }
    }
    const auto appendCheckpoint = [&](const CityCheckpoint& checkpoint, size_t index) {
        const auto rotation = authoredPoseRotation(checkpoint.rotationDegrees);
        const auto transform = placementTransform(checkpoint.position, rotation, checkpoint.scale, rotation[2]);
        const auto firstSurface = draw.surfaces.size();
        appendScene(draw, city, checkpoint.model, transform, opening.durationMs, nullptr, 0, nullptr,
                    checkpoint.animation ? &draw.checkpointMeshes[index] : nullptr, false, false, true);
        return firstSurface;
    };
    if (opening.checkpoint) draw.checkpointFirstSurface = appendCheckpoint(*opening.checkpoint, 0);
    if (opening.payphone) draw.payphoneFirstSurface = appendCheckpoint(opening.payphone->destination, 1);
    if (opening.vehicleObjective && opening.vehicleActor) {
        const auto& actor = opening.actors.at(*opening.vehicleActor);
        draw.vehicleObjectiveFirstSurface = draw.surfaces.size();
        appendScene(draw, city, opening.vehicleObjective->model, actorTransform(actor),
                    opening.durationMs, nullptr, 0, nullptr, &draw.checkpointMeshes[2], false, false, true);
    }
    if (opening.payphone && opening.payphone->postFight.nextCheckpoint) {
        const auto& next = *opening.payphone->postFight.nextCheckpoint;
        draw.nextMissionFirstSurface = appendCheckpoint(next.marker, 3);
        if (next.vehicleCheckpoint)
            draw.hummerRouteFirstSurface = appendCheckpoint(*next.vehicleCheckpoint, 4);
        if (next.weaponShopDriveCheckpoint)
            draw.weaponShopDriveFirstSurface = appendCheckpoint(*next.weaponShopDriveCheckpoint, 5);
        if (next.weaponShopApproach)
            draw.weaponShopApproachFirstSurface = appendCheckpoint(*next.weaponShopApproach, 6);
        if (next.weaponShopEntranceMarker)
            draw.weaponShopEntranceFirstSurface = appendCheckpoint(*next.weaponShopEntranceMarker, 7);
        if (next.returnToLcCheckpoint)
            draw.returnToLcFirstSurface = appendCheckpoint(*next.returnToLcCheckpoint, 8);
        if (next.postLcDriveCheckpoint)
            draw.postLcDriveFirstSurface = appendCheckpoint(*next.postLcDriveCheckpoint, 9);
        for (size_t i = 0; i < next.postLcWalkCheckpoints.size(); ++i)
            if (next.postLcWalkCheckpoints[i])
                draw.postLcWalkFirstSurfaces[i] = appendCheckpoint(*next.postLcWalkCheckpoints[i], 10 + i);
        if (next.cooperNextDriveCheckpoint)
            draw.cooperNextDriveFirstSurface = appendCheckpoint(*next.cooperNextDriveCheckpoint, 13);
        if (next.basketballCheckpoint)
            draw.basketballFirstSurface = appendCheckpoint(*next.basketballCheckpoint, 14);
        if (next.postBasketballDestination)
            draw.postBasketballFirstSurface = appendCheckpoint(*next.postBasketballDestination, 15);
        if (next.repairDriveCheckpoint)
            draw.repairDriveFirstSurface = appendCheckpoint(*next.repairDriveCheckpoint, 16);
        if (next.repairShopApproach)
            draw.repairShopFirstSurface = appendCheckpoint(*next.repairShopApproach, 17);
        if (next.deliveryCheckpoint)
            draw.deliveryFirstSurface = appendCheckpoint(*next.deliveryCheckpoint, 18);
        if (next.elToroCheckpoint)
            draw.elToroFirstSurface = appendCheckpoint(*next.elToroCheckpoint, 19);
        if (next.elToroDestination)
            draw.elToroDestinationFirstSurface = appendCheckpoint(*next.elToroDestination, 20);
        if (next.elToroDriveCheckpoint)
            draw.elToroDriveFirstSurface = appendCheckpoint(*next.elToroDriveCheckpoint, 21);
        if (next.vanDriveCheckpoint)
            draw.vanDriveFirstSurface = appendCheckpoint(*next.vanDriveCheckpoint, 22);
        if (next.vanSecondDriveCheckpoint)
            draw.vanSecondDriveFirstSurface = appendCheckpoint(*next.vanSecondDriveCheckpoint, 23);
        if (next.vanThirdDriveCheckpoint)
            draw.vanThirdDriveFirstSurface = appendCheckpoint(*next.vanThirdDriveCheckpoint, 24);
        if (next.vanFourthDriveCheckpoint)
            draw.vanFourthDriveFirstSurface = appendCheckpoint(*next.vanFourthDriveCheckpoint, 25);
        if (next.script19DriveCheckpoint)
            draw.script19DriveFirstSurface = appendCheckpoint(*next.script19DriveCheckpoint, 26);
        if (next.script19ReturnCheckpoint)
            draw.script19ReturnFirstSurface = appendCheckpoint(*next.script19ReturnCheckpoint, 27);
        if (next.script20DriveCheckpoint)
            draw.script20DriveFirstSurface = appendCheckpoint(*next.script20DriveCheckpoint, 28);
        if (next.script32Checkpoint)
            draw.script32FirstSurface = appendCheckpoint(*next.script32Checkpoint, 29);
        if (next.script33Checkpoint)
            draw.script33FirstSurface = appendCheckpoint(*next.script33Checkpoint, 30);
        if (next.script33DriveCheckpoint)
            draw.script33DriveFirstSurface = appendCheckpoint(*next.script33DriveCheckpoint, 31);
        if (next.script33RaceMarker)
            draw.script33RaceFirstSurface = appendCheckpoint(*next.script33RaceMarker, 32);
        for (size_t index = 0; index < next.script33UnlockedCheckpoints.size(); ++index)
            if (next.script33UnlockedCheckpoints[index])
                draw.script33UnlockedFirstSurfaces[index] = appendCheckpoint(*next.script33UnlockedCheckpoints[index], 33 + index);
        if (next.script36TravelCheckpoint)
            draw.script36TravelFirstSurface = appendCheckpoint(*next.script36TravelCheckpoint, 35);
        if (next.script37Checkpoint)
            draw.script37FirstSurface = appendCheckpoint(*next.script37Checkpoint, 36);
    }
    if (opening.vehicleActor) {
        const auto& actor = opening.actors.at(*opening.vehicleActor);
        if (actor.lights) for (const auto& effect : actor.lights->effects)
            for (size_t mount = 0; mount < actor.lights->mountNodes.size(); ++mount) {
                const auto vertex = draw.vertices.size();
                const auto surface = draw.surfaces.size();
                appendScene(draw, city, effect, identity, 0);
                // OG-263: the car_light children of the opening vehicle's first grab of its pooled
                // scene (no earlier grab left children under its mounts): _resetLights' flags only.
                for (size_t i = surface; i < draw.surfaces.size(); ++i)
                    cityVehicleEffectChildFlags(*draw.surfaces[i].material, CityVehicleEffectChild::carLight, {});
                draw.vehicleLights.push_back({vertex, surface, draw.surfaces.size() - surface,
                    {draw.vertices.begin() + vertex, draw.vertices.end()}});
                auto& light = draw.vehicleLights.back();
                std::set<CitySurfaceNode*> nodes;
                for (size_t i = surface; i < draw.surfaces.size(); ++i) {
                    const auto& node = draw.surfaces[i].node;
                    if (node && nodes.insert(node.get()).second) light.nodes.push_back({node, node->origin});
                }
            }
    }
    if (opening.followCameraMs) {
        CityDrawData terrain;
        appendScene(terrain, city, opening.heightMap, identity, 0);
        for (size_t i = 0; i < terrain.indices.size(); i += 3) {
            draw.terrain.ground.push_back({terrain.vertices[terrain.indices[i]].position,
                                   terrain.vertices[terrain.indices[i+1]].position,
                                   terrain.vertices[terrain.indices[i+2]].position});
        }
        if (draw.terrain.ground.empty()) throw std::runtime_error("Missing retail walking terrain.");
        if (!opening.navigation.buffers.empty()) {
            if (terrain.surfaces.size() != opening.navigation.buffers.size())
                throw std::runtime_error("Heightmap surfaces do not match retail navigation buffers.");
            for (size_t buffer = 0; buffer < terrain.surfaces.size(); ++buffer) {
                const auto& surface = terrain.surfaces[buffer];
                if (surface.firstIndex != draw.terrain.groundNavigation.size() * 3 ||
                    surface.indexCount != opening.navigation.buffers[buffer].roadFlags.size() * 3)
                    throw std::runtime_error("Heightmap triangles do not match retail navigation offsets.");
                for (uint32_t offset = 0; offset < surface.indexCount; offset += 3)
                    draw.terrain.groundNavigation.push_back({static_cast<uint16_t>(buffer),
                                                             static_cast<uint16_t>(offset)});
            }
            const auto cliffBuffer = opening.navigation.materialBuffers[
                static_cast<size_t>(CityNavigation::Material::cliff)];
            const auto& cliff = terrain.surfaces.at(cliffBuffer);
            std::vector<bool> used(cliff.indexCount / 3);
            for (const auto offset : opening.navigation.cliffTriangles)
                if (offset != UINT16_MAX) used.at(offset / 3) = true;
            std::vector<CityTriangle> walls;
            walls.reserve(used.size() + draw.terrain.walls.size());
            for (size_t i = 0; i < used.size(); ++i)
                if (used[i]) walls.push_back(draw.terrain.ground[cliff.firstIndex / 3 + i]);
            // Keep the visual collision for obstacles outside the authored cliff table.
            walls.insert(walls.end(), draw.terrain.walls.begin(), draw.terrain.walls.end());
            draw.terrain.walls = std::move(walls);
        }
        draw.terrain.indexGround(&opening.navigation);
        draw.terrain.indexWalls();
        if (!opening.navigation.buffers.empty()) {
            // OG-313: s_heightmap is the heightmap scene's mesh node (CreateNeighborTris 0x31cc69); PhysicAttributes
            // reads its vertices plus the node's absolute translation.
            if (opening.heightMap.meshes.size() != 1)
                throw std::runtime_error("PhysicAttributes::CreateNeighborTris 0x31cc69: the retail heightmap must hold exactly one mesh.");
            const auto& mesh = opening.heightMap.meshes.front();
            const auto node = std::find_if(opening.heightMap.nodes.begin(), opening.heightMap.nodes.end(),
                [&](const CityNode& candidate) {
                    return std::any_of(candidate.geometry.begin(), candidate.geometry.end(),
                                       [&](const CityGeometryRef& geometry) { return geometry.meshName == mesh.name; });
                });
            if (node == opening.heightMap.nodes.end())
                throw std::runtime_error("PhysicAttributes::CreateNeighborTris 0x31cc69: the retail heightmap mesh has no scene node.");
            if (node->parent != -1)
                throw std::runtime_error("unbound: PhysicAttributes::CreateNeighborTris 0x31cc69 (the retail heightmap node's absolute translation under a parent node)");
            draw.terrain.bindHeightmap(mesh, opening.navigation, node->translation);
        }
    }
    return draw;
}

static const CityCinematicPlacement* cinematicPlacement(const std::vector<CityCinematicPlacement>& placements,
                                                        std::string_view actor, double elapsedMs)
{
    const auto found = std::find_if(placements.rbegin(), placements.rend(), [&](const auto& placement) {
        return placement.timeMs <= elapsedMs && placement.actor == actor;
    });
    return found == placements.rend() ? nullptr : &*found;
}

// OG-546: whether the CityPlayback car's interior is shown and its body drawn from both sides: Vehicle::openDoor 0x313a7d /
// openDoorFromInside 0x3139f9 until onDoorClosed 0x3138d5 finds both doors closed.
static bool cityLevelCarDoorShown(const CityVehiclePose& car)
{
    return car.doorAction || car.jumpOutDoor || (car.physics && car.physics->effects().interiorShown);
}

bool citySurfaceVisible(const CitySurface& surface, const CityOpening& opening, const CityPlayback& playback,
                        std::optional<double> payphoneMs, std::optional<double> missionMs,
                        const CityMissionCinematic* missionScene)
{
    if (surface.payphoneActor) {
        if (!payphoneMs || !opening.payphone) return false;
        if (surface.vehicleInterior)
            return playback.nextMissionVehicleActive && opening.vehicleActor == surface.payphoneActor &&
                playback.vehicle && cityLevelCarDoorShown(*playback.vehicle);
        const auto& actor = opening.actors.at(*surface.payphoneActor);
        const auto loco = playback.locoOpponents.find(actor.name);
        if (playback.payphoneOpponentDisabled && playback.payphoneAttack &&
            actor.name == playback.payphoneAttack->attacker) return false;
        if (missionMs && missionScene) {
            if (const auto* cue = cinematicPlacement(missionScene->placements, actor.name, *missionMs))
                return cue->visible;
        }
        // OG-579: a level car beside the CityPlayback car is drawn at its own pose.
        if (const auto left = playback.leftCars.find(actor.name);
            left != playback.leftCars.end() && left->second.actor == *surface.payphoneActor) return true;
        const auto& next = opening.payphone->postFight.nextCheckpoint;
        if ((!missionScene || (next && (missionScene == &next->locoCooperIntro || missionScene == &next->elToroInterlude ||
                                      missionScene == &next->elToroDeparture || missionScene == &next->vanHandshake || missionScene == &next->vanPoliceReveal ||
                                      missionScene == &next->script36Reinforcements))) &&
            loco != playback.locoOpponents.end()) return !loco->second.disabled;
        if (playback.nextMissionVehicleActive && next &&
            (actor.name == next->postBasketballVehicle || actor.name == "aCooper_00" ||
             actor.name == "aVan_00" || actor.name == "aLincoln_00" || actor.name == "aPickup_00"))
            return opening.vehicleActor == surface.payphoneActor && playback.vehicle.has_value();
        if (playback.nextMissionVehicleActive && next && actor.name == next->targetVehicle)
            return opening.vehicleActor == surface.payphoneActor && playback.vehicle &&
                (!playback.openingMissionsPaid[1] || playback.postLcVehicleActive);
        const auto* placement = cityPayphonePlacement(*opening.payphone,
            actor.name, *payphoneMs);
        return placement && placement->visible;
    }
    if (playback.elapsedMs < surface.startMs || playback.elapsedMs >= surface.endMs) return false;
    const auto* vehicle = playback.vehicle ? &*playback.vehicle : nullptr;
    const bool doorMoving = vehicle && vehicle->doorAction.has_value();
    if (surface.vehicle && opening.vehicleActor) {
        // OG-579: the opening car: left beside the CityPlayback car, that car itself, or no longer in the world.
        const bool bound = !opening.actors.at(*opening.vehicleActor).payphoneOnly;
        const bool left = std::any_of(playback.leftCars.begin(), playback.leftCars.end(), [&](const auto& entry) {
            return !opening.actors.at(entry.second.actor).payphoneOnly;
        });
        if (left) return !surface.vehicleInterior;
        if ((playback.openingCarLeft || playback.nextMissionVehicleActive) && !(bound && vehicle)) return false;
    }
    if (surface.vehicleInterior) return vehicle && cityLevelCarDoorShown(*vehicle) && !playback.nextMissionVehicleActive;
    // OG-504: PlayerTest::hideMesh 0x300d85: the Player's scene node setVisible(false), on foot (FPSCamera::enter
    // 0x333fa6) and, OG-703, in every car he drives (PlayerTest::startDriving 0x303b26, which tests nothing), until an
    // NPC that opens the door shows him (Character::openVehicleDoor 0x2f5046).
    if (surface.player && playback.playerMeshHidden() && !(vehicle && vehicle->occupied && vehicle->driverShown))
        return false;
    return !surface.player || !vehicle || !vehicle->occupied || doorMoving || opening.vehicleSeated.has_value();
}

bool citySurfaceCullBackfaces(const CitySurface& surface, const CityPlayback& playback)
{
    const bool active = surface.payphoneActor.has_value() == playback.nextMissionVehicleActive;
    return surface.vehicleExterior && (!active || !playback.vehicle || !cityLevelCarDoorShown(*playback.vehicle));
}

static void poseCityMarker(const CityScene& model, const CityAnimationClip& clip, const Transform& world,
                           const std::vector<CityCheckpointMesh>& meshes, double elapsedMs, CityVertex* vertices)
{
    const auto time = std::fmod(std::max(0., elapsedMs), clip.durationMs);
    std::vector<Transform> transforms;
    transforms.reserve(model.nodes.size());
    for (size_t i = 0; i < model.nodes.size(); ++i) {
        const auto& node = model.nodes[i];
        CityNode pose{};
        pose.translation = node.translation;
        pose.rotation = node.rotation;
        pose.scale = node.scale;
        bool rotationSampled = false;
        for (const auto& channel : clip.channels)
            if (channel.node == i)
                rotationSampled = applyAnimationChannel(pose, channel, time, clip.durationMs) || rotationSampled;
        const auto& parent = node.parent >= 0 ? transforms.at(node.parent) : world;
        transforms.push_back(compose(parent, sampledNodeTransform(pose, rotationSampled)));
    }
    for (const auto& mesh : meshes) {
        const auto& transform = transforms.at(mesh.node);
        if (mesh.renderNode) mesh.renderNode->origin = transform[3];
        const auto normals = normalTransform(transform);
        for (size_t i = 0; i < mesh.positions.size(); ++i) {
            auto& vertex = vertices[mesh.firstVertex + i];
            vertex.position = point(transform, mesh.positions[i]);
            if (!mesh.normals.empty()) {
                vertex.normal = direction(normals, mesh.normals[i]);
                setReflectionNormal(vertex, direction(transform, mesh.normals[i]), vertex.reflectionNormal[3]);
            }
        }
    }
}

void poseCityCheckpoint(const CityCheckpoint& checkpoint, const std::vector<CityCheckpointMesh>& meshes,
                        double elapsedMs, CityVertex* vertices, const std::array<float, 3>* position)
{
    if (!checkpoint.animation || meshes.empty()) return;
    const auto rotation = authoredPoseRotation(checkpoint.rotationDegrees);
    const auto world = placementTransform(position ? *position : checkpoint.position, rotation, checkpoint.scale,
                                          rotation[2]);
    poseCityMarker(checkpoint.model, *checkpoint.animation, world, meshes, elapsedMs, vertices);
}

void poseCityVehicleObjective(const CityOpening& opening, const CityVehiclePose* vehicle,
                              const std::vector<CityCheckpointMesh>& meshes, double elapsedMs,
                              CityVertex* vertices)
{
    if (!opening.vehicleObjective || !opening.vehicleActor || meshes.empty()) return;
    const auto& actor = opening.actors.at(*opening.vehicleActor);
    const auto world = vehicle
        ? placementTransform(vehicle->position, authoredPoseRotation(actor.rotationDegrees), actor.scale, vehicle->yaw)
        : actorTransform(actor);
    const auto& highlight = *opening.vehicleObjective;
    poseCityMarker(highlight.model, highlight.animation, world, meshes, elapsedMs, vertices);
}

namespace {
std::optional<std::pair<int, int>> groundCell(float x, float y)
{
    constexpr float cellSize = 512;
    const auto column = std::floor(double(x) / cellSize);
    const auto row = std::floor(double(y) / cellSize);
    if (!(column > INT32_MIN && column < INT32_MAX && row > INT32_MIN && row < INT32_MAX))
        return std::nullopt;
    return std::pair{static_cast<int>(column), static_cast<int>(row)};
}
void indexTriangles(const std::vector<CityTriangle>& triangles,
                    std::map<std::pair<int, int>, std::vector<size_t>>& cells)
{
    cells.clear();
    for (size_t index = 0; index < triangles.size(); ++index) {
        const auto& [a, b, c] = triangles[index];
        const auto lo = groundCell(std::min({a[0], b[0], c[0]}), std::min({a[1], b[1], c[1]}));
        const auto hi = groundCell(std::max({a[0], b[0], c[0]}), std::max({a[1], b[1], c[1]}));
        if (!lo || !hi || int64_t(hi->first) - lo->first > 128 || int64_t(hi->second) - lo->second > 128) {
            cells.clear();
            return;
        }
        for (int x = lo->first; x <= hi->first; ++x)
            for (int y = lo->second; y <= hi->second; ++y)
                cells[{x, y}].push_back(index);
    }
}
}

void CityTerrain::indexGround(const CityNavigation* navigation)
{
    groundLinks.clear();
    sidewalkEdges.clear();
    roadEdges.clear();
    roadFlags.clear();
    if (navigation && !groundNavigation.empty()) {
        std::vector<size_t> bufferStarts;
        size_t first = 0;
        for (const auto& buffer : navigation->buffers) {
            bufferStarts.push_back(first);
            first += buffer.roadFlags.size();
        }
        if (first != ground.size() || groundNavigation.size() != ground.size())
            throw std::runtime_error("Retail navigation does not cover the ground index.");
        const auto groundIndex = [&](CityNavigation::TriangleRef reference) {
            return bufferStarts.at(reference.buffer) + reference.indexOffset / 3;
        };
        groundLinks.resize(ground.size());
        sidewalkEdges.resize(ground.size());
        roadEdges.resize(ground.size());
        roadFlags.resize(ground.size());
        const auto road = navigation->materialBuffers[static_cast<size_t>(CityNavigation::Material::road)];
        const auto intersection = navigation->materialBuffers[static_cast<size_t>(CityNavigation::Material::intersection)];
        const auto isRoad = [&](uint16_t buffer) { return buffer == road || buffer == intersection; };
        const auto sidewalk = navigation->materialBuffers[static_cast<size_t>(CityNavigation::Material::sidewalk)];
        for (size_t i = 0; i < groundNavigation.size(); ++i) {
            const auto source = groundNavigation[i];
            auto& links = groundLinks[i];
            const auto flags = navigation->buffers[source.buffer].roadFlags[source.indexOffset / 3];
            roadFlags[i] = flags;
            for (size_t edge = 0; edge < 3; ++edge) {
                if (const auto neighbor = navigation->neighbor(source, edge)) {
                    const auto index = groundIndex(*neighbor);
                    links.push_back(index);
                    if (neighbor->buffer == sidewalk) sidewalkEdges[i][edge] = index;
                    if (isRoad(source.buffer) && isRoad(neighbor->buffer) && cityRoadAllowsExit(flags, edge))
                        roadEdges[i][edge] = index;
                }
            }
            const auto& overlaps = navigation->buffers.at(source.buffer).overlaps.at(source.indexOffset / 3);
            for (const auto target : overlaps) links.push_back(groundIndex(target));
        }
    }
    indexTriangles(ground, groundCells);
}

std::optional<size_t> CityTerrain::pedestrianNeighbor(size_t triangle, std::optional<size_t> previous,
                                                     uint32_t draw, const Vec3* target) const
{
    if (triangle >= sidewalkEdges.size()) return std::nullopt;
    std::array<size_t, 3> candidates{};
    size_t count = 0;
    for (const auto neighbor : sidewalkEdges[triangle])
        if (neighbor && neighbor != previous) candidates[count++] = *neighbor;
    if (count && target) {
        const auto distance = [&](size_t candidate) {
            const auto& [a, b, c] = ground[candidate];
            const auto delta = add(scale(add(add(a, b), c), 1.f / 3), scale(*target, -1));
            return dot(delta, delta);
        };
        return *std::min_element(candidates.begin(), candidates.begin() + count,
                                 [&](size_t a, size_t b) { return distance(a) < distance(b); });
    }
    if (count) return candidates[draw % count];
    for (const auto neighbor : sidewalkEdges[triangle])
        if (neighbor) return neighbor;
    return std::nullopt;
}

namespace {
Vec3 groundTriangleCenter(const CityTriangle& triangle)
{
    const auto& [a, b, c] = triangle;
    return scale(add(add(a, b), c), 1.f / 3);
}

std::optional<Vec3> groundSharedEdge(const CityTriangle& source, const CityTriangle& target)
{
    Vec3 middle{};
    size_t shared = 0;
    for (const auto& vertex : source) {
        if (std::find(target.begin(), target.end(), vertex) == target.end()) continue;
        middle = add(middle, vertex);
        ++shared;
    }
    return shared == 2 ? std::optional{scale(middle, 0.5f)} : std::nullopt;
}
}

std::optional<size_t> CityTerrain::vehicleNeighbor(size_t triangle, std::optional<size_t> previous,
                                                  const Vec3& position, float yaw) const
{
    if (triangle >= roadEdges.size()) return std::nullopt;
    const Vec3 forward{std::sin(yaw * radians), -std::cos(yaw * radians), 0};
    std::optional<size_t> selected;
    float bestAlignment = -1.f;
    for (const auto neighbor : roadEdges[triangle]) {
        if (!neighbor || neighbor == previous) continue;
        const auto& target = ground[*neighbor];
        auto delta = add(groundSharedEdge(ground[triangle], target).value_or(groundTriangleCenter(target)),
                         scale(position, -1));
        if (std::hypot(delta[0], delta[1]) < 1.f)
            delta = add(groundTriangleCenter(target), scale(position, -1));
        const auto distance = std::hypot(delta[0], delta[1]);
        if (distance < 1.f) continue;
        const auto alignment = dot(forward, delta) / distance;
        if (alignment <= bestAlignment) continue;
        bestAlignment = alignment;
        selected = neighbor;
    }
    return selected;
}

std::optional<float> CityTerrain::vehicleRoadSpeed(size_t triangle, int32_t frameRate) const
{
    if (triangle >= roadFlags.size()) return std::nullopt;
    return cityRoadSpeedPerFrame(roadFlags[triangle]) * frameRate;
}

void CityTerrain::indexWalls()
{
    indexTriangles(walls, wallCells);
}

std::optional<std::vector<size_t>> CityTerrain::wallCandidates(float left, float bottom,
                                                               float right, float top) const
{
    if (wallCells.empty()) return std::nullopt;
    const auto lo = groundCell(left, bottom), hi = groundCell(right, top);
    if (!lo || !hi || int64_t(hi->first) - lo->first > 128 || int64_t(hi->second) - lo->second > 128)
        return std::nullopt;
    std::vector<size_t> candidates;
    for (int x = lo->first; x <= hi->first; ++x) {
        for (int y = lo->second; y <= hi->second; ++y) {
            const auto cell = wallCells.find({x, y});
            if (cell != wallCells.end())
                candidates.insert(candidates.end(), cell->second.begin(), cell->second.end());
        }
    }
    std::sort(candidates.begin(), candidates.end());
    candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
    return candidates;
}

std::optional<CityTerrain::RampContact> CityTerrain::rampContact(const Vec3& position, float rise, float drop) const
{
    std::optional<RampContact> found;
    for (size_t i = 0; i < jumpRamps.size(); ++i) {
        for (const auto& [a, b, c] : jumpRamps[i]) {
            const auto height = cityTriangleHeight(a, b, c, position);
            if (height && *height >= position[2] - drop && *height <= position[2] + rise &&
                (!found || *height > found->height))
                found = RampContact{i, *height};
        }
    }
    return found;
}

std::optional<CityTerrain::GroundContact> CityTerrain::groundContact(
    const Vec3& position, std::optional<size_t> preferred, float rise, float drop) const
{
    std::optional<GroundContact> found;
    float closest = std::max(rise, drop) + 1;
    const auto sample = [&](size_t index) {
        const auto& [a, b, c] = ground[index];
        const auto height = cityTriangleHeight(a, b, c, position);
        if (!height) return;
        const auto difference = *height - position[2];
        if (difference >= -drop && difference <= rise && std::abs(difference) < closest) {
            found = GroundContact{index, *height};
            closest = std::abs(difference);
        }
    };
    if (preferred && *preferred < ground.size()) {
        sample(*preferred);
        if (!groundLinks.empty())
            for (const auto target : groundLinks[*preferred]) sample(target);
    }
    if (groundCells.empty()) {
        for (size_t index = 0; index < ground.size(); ++index) sample(index);
    } else if (const auto cell = groundCell(position[0], position[1])) {
        const auto foundCell = groundCells.find(*cell);
        if (foundCell != groundCells.end())
            for (const auto index : foundCell->second) sample(index);
    }
    return found;
}

std::optional<float> CityTerrain::groundHeight(const Vec3& position, float rise, float drop) const
{
    const auto hit = groundContact(position, std::nullopt, rise, drop);
    return hit ? std::optional<float>{hit->height} : std::nullopt;
}

namespace {
float distanceToSegmentSquared(const Vec3& point, const Vec3& first, const Vec3& second)
{
    const auto edge = add(second, scale(first, -1));
    const auto offset = add(point, scale(first, -1));
    const float length = edge[0]*edge[0] + edge[1]*edge[1];
    const auto along = length > 0 ? std::clamp((offset[0]*edge[0] + offset[1]*edge[1])/length, 0.f, 1.f) : 0.f;
    const auto x = offset[0] - along*edge[0], y = offset[1] - along*edge[1];
    return x*x + y*y;
}

bool crossesWall(const CityTerrain& terrain, const Vec3& start, const Vec3& end,
                 float radius, Vec3* normalTravel = nullptr)
{
    const float elevation = std::max(start[2], end[2]) + 55;
    const auto left = std::min(start[0], end[0]) - radius, right = std::max(start[0], end[0]) + radius;
    const auto bottom = std::min(start[1], end[1]) - radius, top = std::max(start[1], end[1]) + radius;
    const auto side = [](const Vec3& a, const Vec3& b, const Vec3& point) {
        return (b[0]-a[0])*(point[1]-a[1]) - (b[1]-a[1])*(point[0]-a[0]);
    };
    const auto candidates = terrain.wallCandidates(left, bottom, right, top);
    const auto& walls = terrain.walls;
    const size_t count = candidates ? candidates->size() : walls.size();
    for (size_t i = 0; i < count; ++i) {
        const auto& wall = walls[candidates ? (*candidates)[i] : i];
        const auto& [a, b, c] = wall;
        if (right < std::min({a[0], b[0], c[0]}) || left > std::max({a[0], b[0], c[0]}) ||
            top < std::min({a[1], b[1], c[1]}) || bottom > std::max({a[1], b[1], c[1]}) ||
            elevation <= std::min({a[2], b[2], c[2]}) || elevation > std::max({a[2], b[2], c[2]})) continue;
        // Slice the face at body height so the bridge deck stays clear of obstacles below it.
        std::array<Vec3, 2> edge{};
        size_t intersections = 0;
        for (size_t i = 0; i < 3; ++i) {
            const auto& first = wall[i];
            const auto& second = wall[(i+1)%3];
            if ((first[2] < elevation) == (second[2] < elevation)) continue;
            const auto ratio = (elevation - first[2]) / (second[2] - first[2]);
            edge[intersections++] = add(first, scale(add(second, scale(first, -1)), ratio));
        }
        if (intersections != 2) continue;
        const auto [first, second] = edge;
        const float startSide = side(first, second, start);
        const float endSide = side(first, second, end);
        const bool crosses = startSide * endSide < 0 &&
            side(start, end, first)*side(start, end, second) <= 0;
        const auto before = distanceToSegmentSquared(start, first, second);
        const auto after = distanceToSegmentSquared(end, first, second);
        // Allow an existing overlap to move away from the face.
        if (!crosses && !(after < radius*radius && after + 0.01f < before)) continue;
        if (!normalTravel) return true;
        const Vec3 normal{first[1] - second[1], second[0] - first[0], 0};
        const auto lengthSquared = dot(normal, normal);
        *normalTravel = lengthSquared > 0 ? scale(normal, (endSide - startSide) / lengthSquared) : Vec3{};
        return true;
    }
    return false;
}

Vec3 carCircleCenter(const CityTerrain::VehicleFootprint& footprint, const Vec3& position,
                     float degrees, float offset)
{
    const auto angle = degrees * radians;
    const auto cosine = std::cos(angle), sine = std::sin(angle);
    return add(position, {sine * offset + cosine * footprint.lateralCenter,
                         -cosine * offset + sine * footprint.lateralCenter, 0});
}

bool crossesWallInCar(const CityTerrain& terrain, const CityTerrain::VehicleFootprint& footprint,
                      const Vec3& start, float startYaw, const Vec3& next, float yaw, Vec3& normalTravel)
{
    // Three overlapping circles approximate the body and bumpers.
    for (const auto offset : footprint.longitudinalCenters) {
        if (crossesWall(terrain, carCircleCenter(footprint, start, startYaw, offset),
                         carCircleCenter(footprint, next, yaw, offset), footprint.radius, &normalTravel)) return true;
    }
    return false;
}

bool crossesTraffic(const CityTerrain::VehicleFootprint& footprint, const Vec3& start,
                    float startYaw, const Vec3& next, float yaw, const std::vector<CityTrafficObstacle>& obstacles,
                    std::optional<size_t> ownSlot)
{
    for (const auto& obstacle : obstacles) {
        if (ownSlot && obstacle.spawnSlot == ownSlot) continue;
        if (std::abs(obstacle.position[2] - next[2]) >= 120.f &&
            std::abs(obstacle.position[2] - start[2]) >= 120.f) continue;
        const auto radius = footprint.radius + obstacle.footprint.radius;
        for (const auto offset : footprint.longitudinalCenters) {
            const auto first = carCircleCenter(footprint, start, startYaw, offset);
            const auto last = carCircleCenter(footprint, next, yaw, offset);
            for (const auto otherOffset : obstacle.footprint.longitudinalCenters) {
                const auto center = carCircleCenter(obstacle.footprint, obstacle.position, obstacle.yaw, otherOffset);
                const auto separation = add(first, scale(center, -1));
                const auto travel = add(last, scale(first, -1));
                const auto before = separation[0] * separation[0] + separation[1] * separation[1];
                if (before < radius * radius &&
                    separation[0] * travel[0] + separation[1] * travel[1] >= 0) continue;
                if (distanceToSegmentSquared(center, first, last) < radius * radius) return true;
            }
        }
    }
    return false;
}
}

bool cityOg537NoCrew()
{
    static const bool off = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG537_NO_CREW");
        return value && std::string_view(value) == "1";
    }();
    return off;
}

bool cityOg531NoCopCarAi()
{
    static const bool off = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG531_NO_COP_CAR_AI");
        return value && std::string_view(value) == "1";
    }();
    return off;
}

bool cityOg560NoCarArrest()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG560_NO_CAR_ARREST");
        return value && std::string_view(value) == "1";
    }();
    return on;
}

bool cityOg532NoArrest()
{
    static const bool off = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG532_NO_ARREST");
        return value && std::string_view(value) == "1";
    }();
    return off;
}

bool cityOg564NoReleaseNotify()
{
    static const bool off = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG564_NO_RELEASE_NOTIFY");
        return value && std::string_view(value) == "1";
    }();
    return off;
}

bool cityOg527LegacyExit()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG527_LEGACY_EXIT");
        return value && std::string_view(value) == "1";
    }();
    // OPENGANGSTAR_OG508_LEGACY_480 routes and draws no driving IHud element (cityDrivingHudRouting): no exit button
    // exists there, so its car button stays the stand-in.
    return on || retailOg508Legacy480();
}

bool cityOg602LegacyDoorFeed()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG602_LEGACY_DOOR_FEED");
        return value && std::string_view(value) == "1";
    }();
    // OPENGANGSTAR_OG527_LEGACY_EXIT (which OPENGANGSTAR_OG508_LEGACY_480 implies) brings back the car button's pre-OG-604
    // stand-ins; the instant entry is the same era's stand-in for the press, so it keeps the pre-OG-602 door feed too.
    return on || cityOg527LegacyExit();
}

bool cityOg623LegacyDoorOrder()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG623_LEGACY_DOOR_ORDER");
        return value && std::string_view(value) == "1";
    }();
    // The pre-OG-602 door feed (OPENGANGSTAR_OG602_LEGACY_DOOR_FEED, and OPENGANGSTAR_OG527_LEGACY_EXIT /
    // OPENGANGSTAR_OG508_LEGACY_480 which imply it) has no walk on PlayerTest: its press enters inside drive(), so it keeps
    // the feed after the world step too. OPENGANGSTAR_OG614_LEGACY_ROOT_MOTION (updateAnim's clip step after the world
    // step, in updatePlayerFight) keeps it as well: its smokes and matrix stay the pre-OG-623 ones.
    return on || cityOg602LegacyDoorFeed() || cityOg614LegacyRootMotion();
}

bool cityOg626LegacyControlOrder()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG626_LEGACY_CONTROL_ORDER");
        return value && std::string_view(value) == "1";
    }();
    // OPENGANGSTAR_OG623_LEGACY_DOOR_ORDER covers OG602_LEGACY_DOOR_FEED, OG527_LEGACY_EXIT, OG508_LEGACY_480 and
    // OG614_LEGACY_ROOT_MOTION (whose updateAnim runs after the world step, so no CControlManager::update can follow it
    // before the step): each keeps its pre-OG-626 output.
    return on || cityOg623LegacyDoorOrder();
}

bool cityOg630LegacySniperReload()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG630_LEGACY_SNIPER_RELOAD");
        return value && std::string_view(value) == "1";
    }();
    // The legacy control order runs the lock block after the world step, inside the control part, with the reload after
    // it: each toggle implying it keeps its pre-OG-630 output.
    return on || cityOg626LegacyControlOrder();
}

bool cityOg631LegacyOnFootReload()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG631_LEGACY_ONFOOT_RELOAD");
        return value && std::string_view(value) == "1";
    }();
    // The legacy sniping reload (and the legacy control order it covers) keeps every reload after the lock block: each
    // toggle implying it keeps its pre-OG-631 output.
    return on || cityOg630LegacySniperReload();
}

bool cityOg633LegacyDoorBeforeLock()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG633_LEGACY_DOOR_BEFORE_LOCK");
        return value && std::string_view(value) == "1";
    }();
    // The legacy on-foot reload (and the legacy sniping reload and control order it covers) runs the reload after the
    // lock block, and the legacy door order runs the door feed after the world step: each toggle implying either keeps
    // its pre-OG-633 output.
    return on || cityOg631LegacyOnFootReload() || cityOg623LegacyDoorOrder();
}

bool cityOg636LegacyHiddenMeshFeed()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG636_LEGACY_HIDDEN_MESH_FEED");
        return value && std::string_view(value) == "1";
    }();
    // The legacy door-before-lock order (and every toggle implying it) keeps the door feed running on the hidden-mesh
    // path: each toggle implying it keeps its pre-OG-636 output.
    return on || cityOg633LegacyDoorBeforeLock();
}

bool cityOg639LegacyNoMeshBit()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG639_LEGACY_NO_MESH_BIT");
        return value && std::string_view(value) == "1";
    }();
    // The legacy hidden-mesh feed (and every toggle implying it) keeps the OG-636 driving half, +0xf0 0x400; the no-arrest
    // diagnostic's Respawn does not zero the Character clock's copy of the word: each keeps its pre-OG-639 output.
    return on || cityOg636LegacyHiddenMeshFeed() || cityOg532NoArrest();
}

bool cityOg637LegacyNoLockOrient()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG637_LEGACY_NO_LOCK_ORIENT");
        return value && std::string_view(value) == "1";
    }();
    // The legacy mesh bit (and every toggle implying it: the legacy hidden-mesh feed, door order, reloads and control
    // order) keeps the lock block without orientTowards and +336 after it: each keeps its pre-OG-637 output.
    return on || cityOg639LegacyNoMeshBit();
}

bool cityOg622LegacyWalk()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG622_LEGACY_WALK");
        return value && std::string_view(value) == "1";
    }();
    // The legacy lock block (and every toggle implying it) keeps the stick walk's stand-in: each keeps its pre-OG-622
    // output. The legacy root motion among them: the run's root motion needs updateAnim before the world step.
    return on || cityOg637LegacyNoLockOrient();
}

bool cityOg614LegacyRootMotion()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG614_LEGACY_ROOT_MOTION");
        return value && std::string_view(value) == "1";
    }();
    return on;
}

bool cityOg562RasterBribe()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG562_RASTER_BRIBE");
        return value && std::string_view(value) == "1";
    }();
    return on;
}

bool cityOg561OpeningRewind()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG561_OPENING_REWIND");
        return value && std::string_view(value) == "1";
    }();
    return on;
}

bool cityOg566IntroStageRewind()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG566_INTRO_STAGE_REWIND");
        return value && std::string_view(value) == "1";
    }();
    return on;
}

bool cityOg572NoSceneRewind()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG572_NO_SCENE_REWIND");
        return value && std::string_view(value) == "1";
    }();
    return on;
}

bool cityOg576NoTitleCarRewind()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG576_NO_TITLE_CAR_REWIND");
        return value && std::string_view(value) == "1";
    }();
    return on;
}

bool cityOg573StageRewind()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG573_STAGE_REWIND");
        return value && std::string_view(value) == "1";
    }();
    return on;
}

bool cityOg565ScriptGatedDeath()
{
    static const bool on = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG565_SCRIPT_GATED_DEATH");
        return value && std::string_view(value) == "1";
    }();
    return on;
}

bool cityOg524NoCopAi()
{
    static const bool off = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG524_NO_COP_AI");
        return value && std::string_view(value) == "1";
    }();
    return off;
}

bool cityPoliceHasContact(const CityTerrain& terrain, const Vec3& officer, const Vec3& player)
{
    const auto delta = add(player, scale(officer, -1));
    // Both retail police controllers use a 3,000 cm alert radius.
    return dot(delta, delta) <= 9000000.f && !crossesWall(terrain, officer, player, 0);
}

void CityPedestrianWalk::advance(const CityTerrain& terrain, CityPlayerPose& pose, float speed,
                                 uint32_t elapsedMs, const std::function<uint32_t()>& random, const Vec3* target,
                                 CityCharacterBody* body)
{
    if (target && std::hypot((*target)[0] - pose.position[0], (*target)[1] - pose.position[1]) < 100.f) {
        pose.clipTimeMs = (pose.walking ? 0 : pose.clipTimeMs) + elapsedMs;
        pose.walking = false;
        return;
    }
    if (!destination && pose.groundTriangle) {
        destination = terrain.pedestrianNeighbor(*pose.groundTriangle, previous, random(), target);
        if (destination) {
            previous = pose.groundTriangle;
            sharedEdge = groundSharedEdge(terrain.ground.at(*previous), terrain.ground.at(*destination));
        }
    }
    const auto arrive = [&] {
        if (sharedEdge) sharedEdge.reset();
        else destination.reset();
    };
    bool moved = false;
    if (destination) {
        const auto center = sharedEdge.value_or(groundTriangleCenter(terrain.ground.at(*destination)));
        const auto dx = center[0] - pose.position[0], dy = center[1] - pose.position[1];
        const auto distance = std::hypot(dx, dy);
        if (distance <= 1.f) {
            arrive();
        } else {
            const auto step = std::min(distance, speed * elapsedMs * 0.001f);
            auto next = add(pose.position, {step * dx / distance, step * dy / distance, 0});
            next[2] = pose.groundZ();
            const auto ground = terrain.groundContact(next, pose.groundTriangle);
            if (ground) next[2] = pose.stepZ(ground->height);
            if (ground && !crossesWall(terrain, pose.position, next, 28)) {
                if (body) {
                    // OG-442: the walk's root motion is the body's velocity (Character::updateAnimation 0x2f3489: the
                    // displacement per second, m/s); the world frame integrates it and the pedestrian's next
                    // NPC::Update reads the position (NPC::UpdateSceneNode 0x2fffce).
                    const float seconds = elapsedMs * 0.001f;
                    if (seconds > 0)
                        body->setRootVelocity(step * dx / distance / seconds / 100.f,
                                              step * dy / distance / seconds / 100.f);
                } else {
                    pose.position = next;
                    pose.groundTriangle = ground->triangle;
                }
                pose.yaw = std::atan2(dx, -dy) / radians;
                moved = true;
                if (step == distance) arrive();
            } else {
                previous = destination;
                destination.reset();
                sharedEdge.reset();
            }
        }
    }
    pose.clipTimeMs = (pose.walking == moved ? pose.clipTimeMs : 0) + elapsedMs;
    pose.walking = moved;
}

void CityAmbientDrive::advance(const CityTerrain& terrain, CityPlayerPose& pose,
                               const CityTerrain::VehicleFootprint& footprint, int32_t frameRate,
                               uint32_t elapsedMs, const std::vector<CityTrafficObstacle>& obstacles,
                               std::optional<size_t> ownSlot, const Vec3* pursuitTarget)
{
    if (!pose.groundTriangle) return;
    if (!destination) {
        const float heading = pursuitTarget
            ? std::atan2((*pursuitTarget)[0] - pose.position[0], pose.position[1] - (*pursuitTarget)[1]) / radians
            : pose.yaw;
        destination = terrain.vehicleNeighbor(*pose.groundTriangle, previous, pose.position, heading);
        if (!destination) return;
        previous = pose.groundTriangle;
        sharedEdge = groundSharedEdge(terrain.ground.at(*previous), terrain.ground.at(*destination));
    }
    if (sharedEdge && std::hypot((*sharedEdge)[0] - pose.position[0], (*sharedEdge)[1] - pose.position[1]) <= 1.f)
        sharedEdge.reset();
    const auto target = sharedEdge.value_or(groundTriangleCenter(terrain.ground.at(*destination)));
    const auto dx = target[0] - pose.position[0], dy = target[1] - pose.position[1];
    const auto distance = std::hypot(dx, dy);
    if (distance <= 1.f) {
        pose.groundTriangle = destination;
        destination.reset();
        return;
    }
    const auto speed = terrain.vehicleRoadSpeed(*pose.groundTriangle, frameRate);
    if (!speed) return;
    const auto step = std::min(distance, *speed * elapsedMs * 0.001f);
    auto next = add(pose.position, {dx * step / distance, dy * step / distance, 0});
    const auto ground = terrain.groundContact(next, pose.groundTriangle, 70, 100);
    if (!ground || (ground->triangle != previous && ground->triangle != destination)) return;
    next[2] = ground->height;
    const auto yaw = std::atan2(dx, -dy) / radians;
    Vec3 normalTravel;
    if (crossesWallInCar(terrain, footprint, pose.position, pose.yaw, next, yaw, normalTravel) ||
        crossesTraffic(footprint, pose.position, pose.yaw, next, yaw, obstacles, ownSlot)) return;
    pose.position = next;
    pose.groundTriangle = ground->triangle;
    pose.yaw = yaw;
    if (step == distance) {
        if (sharedEdge) sharedEdge.reset();
        else {
            pose.groundTriangle = destination;
            destination.reset();
        }
    }
}

// OG-453 / OG-457: PlayerTest's run (PlayerTest::move 0x3026b9, PlayerTest::moveTo 0x302361's setAnim at 0x3024a2)
// replaces any clip Character::setAnimation may interrupt (89, 96, a flinch 83..85, 162, a punch); the player's clock
// goes back to PlayerTest's own animations (-1). Over 86 / 164 it is refused. OG-465: walk and the car entry share it.
static void cityPlayerRunReplacesClip(CityPlayback& playback)
{
    auto& combat = playback.playerCombat;
    if (combat.clock.animation == -1 || !retailAnimationCanBeInterrupted(combat.clock.animation)) return;
    combat.lastAnimation = combat.clock.animation;
    guardRetailAnimationSelection(combat.clock, {-1, 1.f, false, false, false}, combat.movementFlags, false);
}

bool cityPlayerRunBlocked(const CityTerrain& terrain, const std::array<float, 3>& from, const std::array<float, 3>& to)
{
    auto at = from;
    auto ground = terrain.groundContact(at);
    if (!ground) return true;
    at[2] = ground->height;
    std::optional<size_t> triangle = ground->triangle;
    const float length = std::hypot(to[0] - from[0], to[1] - from[1]);
    const int steps = std::max(1, int(std::ceil(length / 10.f)));
    for (int i = 1; i <= steps; ++i) {
        const float t = float(i) / float(steps);
        Vec3 next{from[0] + (to[0] - from[0]) * t, from[1] + (to[1] - from[1]) * t, at[2]};
        const auto hit = terrain.groundContact(next, triangle);
        if (!hit) return true;
        next[2] = hit->height;
        if (crossesWall(terrain, at, next, 28)) return true;
        at = next;
        triangle = hit->triangle;
    }
    return false;
}

// OG-485: PlayerTest's body as its run feeds it (NULL: none, or its collisions removed for the car); defined with
// CityCharacterBodies.
static CityCharacterBody* cityPlayerWalkBody(CityPlayback& playback);
// OG-498: the run's root travel speed: the unarmed run's (CityOpening::runSpeed), or with a carried two-handed gun its
// run 189's (getSpecificAnimation(188)); defined with cityPlayerOwnClip.
static float cityPlayerRunSpeed(const CityPlayback& playback, const CityOpening& opening);

// One step of the player's run of `distance` cm along the unit direction (dx, dy), walk()'s and runPlayerMoveTo's: the
// ground under the next point (CityTerrain::groundContact) and no wall crossed (28 cm), then with a body its root
// velocity (OG-485: PlayerTest::move's run, Character::updateAnimation 0x2f3489's root displacement per second, m/s;
// the world frame integrates it), without one the pose moved. False: the step is refused.
static bool cityPlayerRunStep(const CityTerrain& terrain, CityPlayerPose& pose, CityCharacterBody* body, float dx,
                              float dy, float distance, double elapsed)
{
    if ((!dx && !dy) || distance <= 0) return false;
    auto next = add(pose.position, {dx*distance, dy*distance, 0});
    next[2] = pose.groundZ();
    const auto hit = terrain.groundContact(next, pose.groundTriangle);
    if (!hit) return false;
    next[2] = pose.stepZ(hit->height);
    if (crossesWall(terrain, pose.position, next, 28)) return false;
    if (body) {
        // OG-485: PlayerTest::move's run sets the body's velocity (Character::updateAnimation 0x2f3489: the
        // root displacement per second, m/s); the world frame integrates it and PlayerTest::UpdateSceneNode
        // reads the position after the physics loop. CityRender's ground and wall guards decide the step.
        const auto seconds = float(elapsed * 0.001);
        body->setRootVelocity(dx * distance / seconds / 100.f, dy * distance / seconds / 100.f);
    } else {
        pose.position = next;
        pose.groundTriangle = hit->triangle;
    }
    return true;
}

// OG-622: PlayerTest::move over the player's pose, Character clock and playback words; defined with the melee body.
static bool cityPlayerStickMove(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain,
                                std::array<float, 2> input, const std::array<float, 3>& forward,
                                const CityPlayerMove& move);

void CityPlayback::walk(const CityOpening& opening, const CityTerrain& terrain,
                        std::array<float, 2> input, double deltaMs, const std::array<float, 3>& forward,
                        const std::optional<CityPlayerMove>& move)
{
    if (move.has_value() != playerMoveOnClock)
        throw std::logic_error("OG-622: CityPlayback::walk's PlayerTest::move words do not match playerMoveOnClock.");
    const auto& actor = openingPlayer(opening);
    if (!player) {
        player = CityPlayerPose{actor.position, authoredPoseYaw(actor.rotationDegrees[2])};
        if (const auto hit = terrain.groundContact(player->position)) {
            player->position[2] = hit->height;
            player->groundTriangle = hit->triangle;
        }
    }
    // OG-485: PlayerTest's body (created with the player), bound for this frame's world frame.
    prepareCharacterBodies(opening, terrain, false);
    auto* const body = cityPlayerWalkBody(*this);
    auto& pose = *player;
    const auto length = std::hypot(input[0], input[1]);
    const auto elapsed = std::clamp(deltaMs, 0., 50.);
    bool moving = false;
    // OG-622: PlayerTest::move itself (handleStickMove 0x32e615: only a magnitude above 0); the frame's
    // updatePlayerAnimation moves the body.
    if (move && length > 0 && cityPlayerStickMove(*this, opening, terrain, input, forward, *move)) pose.walking = true;
    // OG-148: PlayerTest::move's basis is the direction from CameraManager::getPosition() to the
    // player (from the player to its target with a target): forward along it and screen right
    // cross(forward, +Z), the same cross(forward, up) basis cityCameraMatrix renders with.
    const auto planar = std::hypot(forward[0], forward[1]);
    if (!move && length > 0 && planar > 0.001f) {
        const auto fx = forward[0] / planar, fy = forward[1] / planar;
        const auto x = (fy * input[0] + fx * input[1]) / length;
        const auto y = (-fx * input[0] + fy * input[1]) / length;
        const auto distance = float(elapsed * 0.001) * cityPlayerRunSpeed(*this, opening) * std::min(length, 1.f);
        const auto step = [&](float dx, float dy) {
            if (!cityPlayerRunStep(terrain, pose, body, dx, dy, distance, elapsed)) return false;
            pose.yaw = std::atan2(dx, -dy) / radians;
            return true;
        };
        moving = step(x, y) || step(x, 0) || step(0, y);
    }
    // OG-602: while PlayerTest::moveTo's run moves the player (runPlayerMoveTo, the door feed's), a frame without a stick
    // step leaves the run clip to it.
    if (!move && (moving || !playerMoveToRun)) {
        pose.clipTimeMs = (pose.walking == moving ? pose.clipTimeMs : 0) + elapsed;
        pose.walking = moving;
    }
    // OG-453: PlayerTest::move's run animation replaces the combat idle 89 (Character::setAnimation 0x2f1d91 accepts
    // over a looped clip); the player's clock goes back to PlayerTest's own animations (-1). OG-457: PlayerTest::move
    // 0x3026b9 returns only over an animation canAnimationBeInterrupted refuses (86, 164: no walk then), so the run
    // replaces any other clip on the clock: 96, a flinch 83..85, 162.
    if (moving) cityPlayerRunReplacesClip(*this);
    if (timeAfterCheckpointMs) {
        *timeAfterCheckpointMs += deltaMs;
    } else if (opening.checkpoint && elapsedMs >= opening.durationMs) {
        const auto offset = add(pose.position, scale(opening.checkpoint->position, -1));
        if (std::sqrt(dot(offset, offset)) < opening.checkpoint->radius)
            timeAfterCheckpointMs = 0;
    }
}

bool CityPlayback::canEnterShop(const CityCheckpoint& entrance) const
{
    if (!player || playerHealth <= 0 || controlsLocked() || (vehicle && vehicle->occupied)) return false;
    const auto offset = add(player->position, scale(entrance.position, -1));
    return std::sqrt(dot(offset, offset)) < entrance.radius;
}

bool CityPlayback::creditOpeningMission(size_t mission, int32_t reward)
{
    if (mission >= openingMissionsPaid.size() || openingMissionsPaid[mission] || reward < 0) return false;
    playerCash += std::min(reward, INT32_MAX - playerCash);
    openingMissionsPaid[mission] = true;
    return true;
}

bool CityPlayback::buyShopService(CityShopService service, uint32_t price)
{
    if (playerHealth <= 0 || playerCash < 0 || price > static_cast<uint32_t>(playerCash)) return false;
    if (service == CityShopService::vest)
        playerArmor = playerMaxArmor;
    else
        playerHealth = playerMaxHealth;
    playerCash -= static_cast<int32_t>(price);
    return true;
}

void CityPlayback::damagePlayer(int32_t amount, bool bypassArmor)
{
    if (amount <= 0) return;
    if (!bypassArmor && playerArmor > 0) {
        const auto absorbed = std::min(amount, playerArmor);
        playerArmor -= absorbed;
        amount -= absorbed;
    }
    playerHealth -= std::min(amount, playerHealth);
}

std::optional<CityPlayerPose> citySpawnPointPose(const CitySpawnPoint& point, const CityTerrain& terrain)
{
    const auto ground = terrain.groundContact(point.position, std::nullopt, 300, 300);
    if (!ground) return std::nullopt;
    CityPlayerPose pose{point.position, authoredPoseYaw(point.rotation[2])};
    pose.position[2] = ground->height;
    pose.groundTriangle = ground->triangle;
    return pose;
}

bool CityPlayback::spawnVehicle(const CityActor& actor, const CityTerrain& terrain,
                                std::array<float, 3> position, float yaw, bool hasVehicle)
{
    // OG-484: the Enable's list-0 place (CityVehiclePose::listZeroAdded): a car still the playback car under the same
    // level name is enabled and keeps its place (LevelObject::enable returns at once); otherwise GameObjectManager::Add
    // appends it.
    const auto listZeroKept = vehicle && vehicle->listZeroActor == actor.name ? std::optional(vehicle->listZeroAdded)
                                                                                : std::nullopt;
    auto placed = enabledVehicle(actor, terrain, position, yaw, listZeroKept, hasVehicle);
    if (!placed) return false;
    vehicle = std::move(*placed);
    return true;
}

std::optional<CityVehiclePose> CityPlayback::enabledVehicle(const CityActor& actor, const CityTerrain& terrain,
                                                            std::array<float, 3> position, float yaw,
                                                            std::optional<std::uint64_t> listZeroKept, bool hasVehicle)
{
    const auto hit = terrain.groundContact(position, std::nullopt, 120, 120);
    if (!hit && !hasVehicle) return std::nullopt;
    if (hit) position[2] = hit->height;
    CityVehiclePose car{position, yaw};
    car.listZeroAdded = listZeroKept ? *listZeroKept : nextListZeroAdd();
    car.listZeroActor = actor.name;
    if (hit) car.groundTriangle = hit->triangle;
    car.health = actor.vehicleHealth.value_or(0);
    car.maxHealth = actor.vehicleMaxHealth;
    car.damageEnabled = actor.vehicleDamageEnabled;
    return car;
}

const CityVehiclePose* CityPlayback::namedCar(const CityOpening& opening, std::string_view name) const
{
    if (name.empty()) return nullptr;
    if (vehicle && opening.vehicleActor && opening.actors.at(*opening.vehicleActor).name == name) return &*vehicle;
    const auto left = leftCars.find(name);
    return left == leftCars.end() ? nullptr : &left->second.pose;
}

CityVehiclePose* CityPlayback::namedCar(const CityOpening& opening, std::string_view name)
{
    return const_cast<CityVehiclePose*>(std::as_const(*this).namedCar(opening, name));
}

void CityPlayback::pushLeftCars(const CityOpening& opening, const CityTerrain& terrain)
{
    for (auto& [name, left] : leftCars) {
        pushVehiclePose(opening.actors.at(left.actor), terrain, left.pose);
        auto& physics = *left.pose.physics;
        physics.setDriving(false);
        physics.setFollowing(false);
        // OG-509: a car that is not the CityPlayback car runs its own Vehicle::Update dead timer and explode, unless the
        // CityPlayback path exploded it before it was left.
        if (!left.pose.exploded && !left.pose.explosionFinished) physics.setOwnsExplosion(true);
    }
}

void CityPlayback::readLeftCars(const CityTerrain& terrain, double deltaMs)
{
    for (auto& [name, left] : leftCars) {
        if (!left.pose.physics) continue; // enabled in this frame after the world step
        readVehicleFrame(terrain, left.pose, left.pose.physics->frame(), deltaMs);
        const auto state = left.pose.physics->vehicle().state();
        left.pose.exploded = left.pose.exploded || state.exploding || state.explosionFlag != 0; // +900 / +421
    }
}

// OG-295: the car keeps a pose it already has; otherwise it is placed at the vehicle actor's level
// placement (on the opening checkpoint's floor before the next mission's car is active).
bool CityPlayback::placeOpeningVehicle(const CityOpening& opening, const CityTerrain& terrain)
{
    if (vehicle) return true;
    if (!opening.vehicleActor || !opening.checkpoint)
        throw std::logic_error("Opening vehicle placement without the opening vehicle actor and checkpoint.");
    const auto& actor = opening.actors[*opening.vehicleActor];
    auto location = actor.position;
    if (!nextMissionVehicleActive) location[2] = opening.checkpoint->position[2];
    return spawnVehicle(actor, terrain, location, authoredPoseYaw(actor.rotationDegrees[2]));
}

CityVehiclePose* CityPlayback::driveGatedCar(const CityOpening& opening, const CityTerrain& terrain)
{
    if (!opening.vehicleActor || !opening.checkpoint || !player || openingVehicleRetired()) return nullptr;
    // OG-579: the level car itself is left in the world (a wreck, or beside another car): no second one is placed.
    if (!vehicle && leftCars.count(opening.actors[*opening.vehicleActor].name)) return nullptr;
    if (!placeOpeningVehicle(opening, terrain)) return nullptr;
    if (!nextMissionVehicleActive && !openingCarLeft &&
        (!timeAfterCheckpointMs || *timeAfterCheckpointMs < opening.checkpoint->nextTutorial.startMs)) return nullptr;
    auto& car = *vehicle;
    if (car.exploded) return nullptr;
    return &car;
}

bool CityPlayback::advancePlayerDoorAction(const CityActor& actor, const CityOpening& opening, CityVehiclePose& car,
                                           double deltaMs, CityDoorSounds& sounds)
{
    if (!car.doorAction) return false;
    if (car.driverThrow) { // OG-686: the caller's switchAnim ends it (case 26 / 28)
        car.driverThrow->elapsedMs += deltaMs;
        return true;
    }
    car.doorAction->elapsedMs += deltaMs;
    if (!vehicleDoorFrame(actor, car, opening).first) {
        const auto& door = *car.doorAction;
        // OG-546: a Vehicle's own door plays sound 113 itself, where its close or exit clip ends.
        const bool vehicleDoor = car.physics && car.physics->vehicle().isDoorOpened(door.side == 0);
        sounds.closed = !door.vehicleDoor && !vehicleDoor && (door.exiting || doorClip(actor, door.side, "car_close_door"));
        // OG-707: with a PlayerTest the exit stays locked until its finishedStopDriving 0x301df9, which unlocks (0x301e9a)
        // after CControlManager::exitCar has put the on-foot handler back: no button reaches the driving handler between.
        endDoorAction(door.exiting && opening.vehicleCharacterClips && playerStopDriving);
    }
    return car.doorAction && opening.vehicleCharacterClips;
}

CityDoorSounds CityPlayback::stepPlayerDoorBeforeFeed(const CityOpening& opening, const CityTerrain& terrain,
                                                      double deltaMs, bool interact)
{
    if (!doorStepBeforeDrive)
        throw std::logic_error("OG-623: stepPlayerDoorBeforeFeed without the door feed before the world step.");
    auto* gated = driveGatedCar(opening, terrain);
    if (!gated) return {};
    auto& car = *gated;
    const auto& actor = opening.actors[*opening.vehicleActor];
    // OG-465: the car button as the lock stood before this frame's door progress (drive()'s test).
    interact = interact && carButtonAccepted();
    CityDoorSounds sounds;
    if (advancePlayerDoorAction(actor, opening, car, deltaMs, sounds)) return sounds;
    // OG-602: the press reaches the on-foot handler (drive()'s report, see there).
    if (interact && !car.occupied && doorWalkOnPlayerTest) carEnterPressed = true;
    return sounds;
}

CityDoorSounds CityPlayback::drive(const CityOpening& opening, const CityTerrain& terrain,
                                  std::array<float, 2> input, double deltaMs, bool interact)
{
    stepDriverPulls(opening, terrain); // OG-595
    auto* gated = driveGatedCar(opening, terrain);
    if (!gated) return {};
    auto& car = *gated;
    const auto& actor = opening.actors[*opening.vehicleActor];
    // OG-465: the frame's events precede the updates (onEvent from the event pump): the car button is dropped under the
    // lock as it stood before this frame's door progress.
    // OG-623: with doorStepBeforeDrive the caller's stepPlayerDoorBeforeFeed took the press (carEnterPressed) and advanced
    // the door clip before the door feed; the press is not read again here.
    interact = !doorStepBeforeDrive && interact && carButtonAccepted();
    CityDoorSounds sounds;
    // OG-608: the jump-out's Vehicle::openDoorFromInside door clip runs on the Vehicle's door timeline (setDoorAnim
    // 0x30a52d: scale doorAnimationScale) while the car goes on (no doorAction: no player clip, no early return); at its
    // end the timeline callback's Vehicle::onDoorClosed 0x3138d5 plays sound 113, as at the exit's door clip.
    if (car.jumpOutDoor) {
        car.jumpOutDoor->elapsedMs += deltaMs * car.jumpOutDoor->rate;
        const auto* clip = doorClip(actor, car.jumpOutDoor->side, "car_exit_car");
        if (!clip || car.jumpOutDoor->elapsedMs >= clip->durationMs) {
            car.jumpOutDoor.reset();
            sounds.closed = true;
        }
    }
    // OG-623: with doorStepBeforeDrive the clip advanced before the feed (stepPlayerDoorBeforeFeed); a door clip the feed
    // started this frame (updateCarInteraction case 1's Vehicle::openDoor) or one still playing returns here as before.
    if (doorStepBeforeDrive) {
        if (car.doorAction && opening.vehicleCharacterClips) return sounds;
    } else if (advancePlayerDoorAction(actor, opening, car, deltaMs, sounds)) {
        return sounds;
    }
    const auto startDoorAction = [&](size_t side, bool exiting) {
        if (!doorClip(actor, side, exiting ? "car_exit_car" : "car_open_door")) return;
        beginDoorAction(side, exiting);
        sounds.opening = true;
    };
    // OG-148: the camera changes belong to PlayerTest's car interaction (CControlManager::enterCar
    // enterMode(2, car, 0.1) after the close-door clip; goToSide at the exit and exitCar's
    // enterMode(0, player, 0.3)), which the host's RetailPlayer feed calls (CAMERA.md).
    // OG-602: with the walk on PlayerTest (doorWalkOnPlayerTest) the press is reported to the door feed, whose
    // initDriving(true) stores +368 and whose PlayerTest::Update move-to block (RetailPlayer::updateMoveTo) walks the
    // player to the door; the door clips start from case 1's Vehicle::openDoor (beginPlayerCarEntry). The press changes
    // no Vehicle: the parked car steps below as on any other frame.
    if (interact && !car.occupied && doorWalkOnPlayerTest) carEnterPressed = true;
    if (interact && !car.occupied && !doorWalkOnPlayerTest) {
        const auto distance = add(player->position, scale(car.position, -1));
        if (std::hypot(distance[0], distance[1]) <= 350 && std::abs(distance[2]) <= 180) {
            // OG-465: the press is PlayerTest::initDriving(true); the approach's run (PlayerTest::moveTo 0x3024a2)
            // replaces a punch or the combat idle before the door clips, which this immediate entry compresses.
            cityPlayerRunReplacesClip(*this);
            const auto yaw = car.yaw * radians;
            const auto side = distance[0] * std::cos(yaw) + distance[1] * std::sin(yaw) >= 0 ? 0u : 1u;
            sounds.opening = beginPlayerCarEntry(opening, side);
        }
        return sounds;
    }
    if (!car.occupied) {
        // OG-425: GS3DStuff::update steps every eligible Vehicle, driven or not: a parked car the player left
        // keeps its Vehicle (coasting, Vehicle::Update's stop below 0.1 m/s).
        // OG-602: the walk's press loads the Vehicle of a car never stepped (the original's exists from Vehicle::Load):
        // PlayerTest::moveTo reads its door dummies from the next frame on, after this frame's world step posed them
        // (CityVehicleWorld's animateRoot).
        if (car.physics || carEnterPressed) stepVehiclePhysics(actor, terrain, car, {0, 0}, deltaMs);
        return sounds;
    }
    car.seatedMs += deltaMs;
    // OG-604: the car button is the CDrivingControlHandler's (CityRender's cityDrivingButtonRaise: onEvent 0x32dce0's
    // +510 byte, canGoToPoint of each door, PlayerTest::stopDriving(6, left)); `interact` no longer exits a seat. The exit
    // animation below plays for a PlayerTest exit: updateCarInteraction case 6's Vehicle::openDoorFromInside of the
    // car button's or a script's ActorGetOut stopDriving (scriptedVehicleExit), on the car button's door first
    // (buttonExitSide). Without a CDrivingControlHandler bound to the car button (carButtonOnHandler: CityRender binds it
    // unless OPENGANGSTAR_OG527_LEGACY_EXIT=1) the pre-OG-604 stand-in stays: `interact` below 90 cm/s.
    const bool legacyButtonExit = !carButtonOnHandler && interact && std::abs(car.speed) < 90;
    if (!car.airborne && (scriptedVehicleExit || legacyButtonExit)) {
        const auto angle = car.yaw * radians;
        // Side -210 is the right door (1), +210 the left (0).
        std::array<float, 2> sides{-210.f, 210.f};
        if (car.buttonExitSide && *car.buttonExitSide == 0) sides = {210.f, -210.f};
        // OG-686 review: the original's only test is canGoToPoint before the press; stopDriving then puts the player beside
        // the door at PhysicAttributes::GetHeight's Z, whatever the drop. With no side that passes these tests he would
        // stay in +372 8 with the controls locked for good, so the second pass takes the nearest ground without them.
        for (const bool anyGround : {false, true})
            for (const float side : sides) {
                auto exit = add(car.position, {std::cos(angle) * side, std::sin(angle) * side, 0});
                const auto hit = anyGround ? terrain.groundContact(exit, car.groundTriangle, 1e6f, 1e6f)
                                           : terrain.groundContact(exit, car.groundTriangle);
                if (!hit) continue;
                exit[2] = hit->height;
                if (!anyGround && crossesWall(terrain, car.position, exit, 28)) continue;
                *player = CityPlayerPose{exit, car.yaw};
                player->groundTriangle = hit->triangle;
                car.occupied = false;
                scriptedVehicleExit = false;
                car.buttonExitSide.reset();
                car.speed = 0;
                car.gear = 1;
                car.updateLights(false);
                startDoorAction(side > 0 ? 0u : 1u, true);
                return sounds;
            }
    }
    car.updateLights(input[1] < 0, deltaMs);
    // OG-425: the original Vehicle drives the car (CityPlayback::stepVehiclePhysics). OG-421: input[0] > 0 is
    // screen right (D, Right, the stick deflected right), and screen right is cross(forward, +Z) (cityCameraMatrix,
    // CMatrix4::buildCameraLookAtMatrix 0x2563f5). CDrivingControlHandler::onEvent passes the event's positive and
    // amount straight to Vehicle::turn 0x307d61 (0x32db4a..0x32db50), which stores the positive at +336; Vehicle::
    // UpdatePhysic 0x30d6c9 then calls SetXForm(pivot, angle - turn) with the turn's sign +1.0 for it (0x30e006..
    // 0x30e10a): the body turns clockwise seen from +Z, forwards, in reverse and at rest (the speed factor reads
    // +976, which Vehicle::Update stores from sqrt, 0x313f9e..0x31403c, so it is never negative).
    stepVehiclePhysics(actor, terrain, car, input, deltaMs);
    return sounds;
}

int CityVehiclePose::v6EngineRpm(unsigned profile, float speedRange) const
{
    constexpr int idle = 1000, maximum = 5000;
    const auto kmh = vehicleSpeedKmh(speed);
    if (kmh <= 1 || speedRange <= 0) return idle;
    const auto& settings = gearProfiles.at(profile);
    const auto& thresholds = settings.shiftSpeeds;
    const auto current = std::clamp(gear, 1, settings.gearCount);
    const float start = current > 1 ? thresholds.at(current - 2) : 0;
    const float span = current < settings.gearCount ? thresholds.at(current - 1) - start
        : start - thresholds.at(current - 3);
    // _adjustEnginePitch subtracts the untraversed part of the current gear's speed interval.
    const float fraction = std::clamp((float(kmh) - start) / span, 0.f, 1.f);
    const float equivalent = std::max(0.f, float(kmh) - (1 - fraction) * span);
    return idle + static_cast<int>(equivalent / speedRange * (maximum - idle));
}

void CityVehiclePose::updateLights(bool braking, double deltaMs)
{
    // Vehicle::UpdatePhysic selects one pair using the cached result of getVelDirec.
    // With the brake held at rest or the rear deformed, retail retains the selected pair.
    constexpr float movingThreshold = 0.001f; // Retail 0.00001 m/s, converted to cm/s.
    if (!braking || exploded) {
        lightEffects = {};
        lightTimeMs = 0;
    } else if (static_cast<double>(rearDeformation) < 0.35 && std::abs(speed) > movingThreshold) {
        lightEffects = {speed > 0, speed < 0};
        // Retail jumps the selected timeline to its start and enables playback.
        lightTimeMs = 0;
    } else if (lightEffects[0] || lightEffects[1]) {
        lightTimeMs += std::max(0., deltaMs);
    }
}

void CityVehiclePose::applyDamage(int32_t amount)
{
    if (!damageEnabled && !occupied) return;
    health = static_cast<int32_t>(std::clamp(int64_t(health) - amount,
        int64_t(std::numeric_limits<int32_t>::min()), int64_t(std::numeric_limits<int32_t>::max())));
}

void CityVehiclePose::updateExplosion(double deltaMs)
{
    // OG-434: Vehicle::Update 0x313b01 takes its finished branch while +901 is set (the death water set it): the
    // dead-timer / explode branch is not reached, the car never explodes.
    if (health > 0 || exploded || explosionFinished) return;
    // Vehicle::Update calls explode once the dead vehicle's timer reaches 5000 ms.
    destroyedMs += std::max(0., deltaMs);
    if (destroyedMs < 5000) return;
    exploded = true;
    speed = 0;
    steering = 0;
}

CityVehiclePose::DamageEffect CityVehiclePose::damageEffect() const
{
    // OG-434: the finished branch (+901) shows no smoke or fire: it resets the glass / light timelines and stops the
    // fire sound 119; the damage-effect branch is not reached.
    if (exploded || explosionFinished || maxHealth <= 0) return DamageEffect::none;
    if (health <= 0) return DamageEffect::fire;
    // Vehicle::Update compares the float health ratio against a double 0.3.
    const float ratio = static_cast<float>(health) / static_cast<float>(maxHealth);
    return static_cast<double>(ratio) < 0.3 ? DamageEffect::smoke : DamageEffect::none;
}

void CityPlayback::updateMission(const CityOpening& opening, double deltaMs, RetailMission& mission)
{
    const bool alreadyExploded = vehicle && vehicle->exploded;
    if (vehicle) vehicle->updateExplosion(deltaMs);
    // Explosion::drawExplosion sets Explosion::s_cameraShakeTimer to 1000; CameraManager::update
    // decays it (cityCameraUpdate).
    if (vehicle && vehicle->exploded && !alreadyExploded) cameraShakeTimer = 1000;
    if (missionFailure || !opening.vehicleActor || nextMissionVehicleActive) return;
    if (!opening.vehicleProtection || elapsedMs < opening.vehicleProtection->startMs) return;
    const auto& protection = *opening.vehicleProtection;
    if (!protectionRegistered && !(payphoneActive && opening.payphone && opening.payphone->clearConditionsOnDeparture)) {
        // OG-149: the script's ProtectCar is ScriptManager::missionRegisterCondition 0x33e869.
        retailMissionRegisterCondition(mission, missionConditions, RetailProtectionTarget::vehicle, protection.target,
                                       protection.failureCause);
        protectionRegistered = true;
    }
}

bool CityPlayback::presentMissionFailure(const RetailMission& mission, int32_t& presentedFailures)
{
    const bool failedItself = mission.failureCount() > presentedFailures && !missionFailure;
    if (failedItself) {
        missionFailure = mission.failureCause();
        ++missionFailureCount;
    }
    presentedFailures = mission.failureCount();
    return failedItself;
}

void CityPlayback::missionConditionPlayer(RetailMissionConditionSlots::Frame& frame,
                                          const std::array<float, 3>& own) const
{
    struct Player final : RetailMissionPlayer {
        const CityPlayback& playback;
        const std::array<float, 3>& own;
        Player(const CityPlayback& p, const std::array<float, 3>& position) : playback(p), own(position) {}
        uint32_t playerFlags240() override
        {
            const auto& p = playback;
            const bool seated = p.playerInVehicleFlag ? p.playerInVehicleFlag() : p.vehicle && p.vehicle->occupied;
            return seated ? 0x400u : 0u;
        }
        bool playerHasVehicle() override
        {
            const auto& p = playback;
            return p.vehicle && (p.playerHoldsCar ? p.playerHoldsCar() : p.vehicle->occupied);
        }
        std::array<float, 3> playerVehiclePosition() override { return playback.vehicle->position; }
        std::array<float, 3> playerPosition() override { return own; }
    } reads(*this, own);
    frame.playerPosition = retailStayBetweenPlayerPosition(reads);
    frame.stayWithinPosition = retailStayWithinPlayerPosition(reads);
}

RetailMissionConditionSlots::Frame CityPlayback::missionConditionFrame(const CityOpening& opening) const
{
    const CityActor* actor = opening.vehicleActor ? &opening.actors.at(*opening.vehicleActor) : nullptr;
    if (!player && !actor)
        throw std::logic_error("Mission conditions are evaluated without a player or the opening vehicle.");
    RetailMissionConditionSlots::Frame frame;
    frame.cinematic = activeDialogue.has_value();
    missionConditionPlayer(frame, player ? player->position : actor->position); // OG-646
    frame.findTarget = [this, actor](std::string_view name) -> std::optional<RetailMissionTargetState> {
        const auto npc = locoOpponents.find(name);
        if (npc != locoOpponents.end())
            return RetailMissionTargetState{npc->second.pose.position, npc->second.health <= 0};
        // OG-579: a level car beside the CityPlayback car is the same named Vehicle (ProtectCar's target).
        if (const auto left = leftCars.find(name); left != leftCars.end())
            return RetailMissionTargetState{left->second.pose.position, left->second.pose.health <= 0,
                                            left->second.pose.exploded};
        if (!actor || name != actor->name) return std::nullopt;
        return RetailMissionTargetState{vehicle ? vehicle->position : actor->position,
            (vehicle ? vehicle->health : actor->vehicleHealth.value_or(0)) <= 0, vehicle && vehicle->exploded};
    };
    return frame;
}

static std::vector<std::optional<float>> cityVehicleWheelContacts(const CityActor& actor, const CityVehiclePose& vehicle,
                                                                 const std::vector<CityWheelRange>& wheels,
                                                                 const CityTerrain& terrain)
{
    const auto angle = (vehicle.yaw - authoredPoseYaw(actor.rotationDegrees[2])) * radians;
    const auto s = std::sin(angle), c = std::cos(angle);
    std::vector<std::optional<float>> heights;
    heights.reserve(wheels.size());
    for (const auto& wheel : wheels) {
        const auto rest = add(wheel.pivot, scale(actor.position, -1));
        const Vec3 ground{vehicle.position[0] + c*rest[0] - s*rest[1],
                          vehicle.position[1] + s*rest[0] + c*rest[1], vehicle.position[2]};
        if (vehicle.airborne) {
            heights.push_back(std::nullopt);
            continue;
        }
        const auto hit = terrain.groundContact(ground, vehicle.groundTriangle, wheel.radius, wheel.radius);
        const auto ramp = terrain.rampContact(ground, wheel.radius, wheel.radius);
        if (ramp && (!hit || ramp->height >= hit->height))
            heights.push_back(ramp->height - ground[2]);
        else
            heights.push_back(hit ? std::optional<float>{hit->height - ground[2]} : std::nullopt);
    }
    return heights;
}

std::vector<float> cityVehicleWheelOffsets(const CityActor& actor, const CityVehiclePose& vehicle,
                                          const std::vector<CityWheelRange>& wheels, const CityTerrain& terrain)
{
    std::vector<float> heights;
    heights.reserve(wheels.size());
    if (vehicle.suspension.empty()) {
        for (const auto height : cityVehicleWheelContacts(actor, vehicle, wheels, terrain))
            heights.push_back(height.value_or(0));
    } else {
        for (const auto& wheel : vehicle.suspension) heights.push_back(wheel.height);
    }
    return heights;
}

void updateCityVehicleSuspension(const CityActor& actor, CityVehiclePose& vehicle,
                                  const std::vector<CityWheelRange>& wheels, const CityTerrain& terrain,
                                  double deltaMs)
{
    if (!actor.suspension || wheels.empty() || vehicle.exploded) return;
    const auto& settings = *actor.suspension;
    const auto ground = cityVehicleWheelContacts(actor, vehicle, wheels, terrain);
    if (wheels.size() == 4 && std::all_of(ground.begin(), ground.end(),
            [](const auto& height) { return height.has_value(); })) {
        // Vehicle::stepPhysic uses the differences of the front/rear and left/right wheel midpoints.
        Vec3 longitudinal{}, lateral{};
        const auto restYaw = authoredPoseYaw(actor.rotationDegrees[2]) * radians;
        const auto c = std::cos(restYaw), s = std::sin(restYaw);
        for (size_t i = 0; i < wheels.size(); ++i) {
            const auto& wheel = wheels[i];
            const auto offset = add(wheel.pivot, scale(actor.position, -1));
            const Vec3 contact{c*offset[0] + s*offset[1], -s*offset[0] + c*offset[1], *ground[i]};
            longitudinal = add(longitudinal, scale(contact, wheel.steers ? -0.5f : 0.5f));
            lateral = add(lateral, scale(contact, wheel.left ? 0.5f : -0.5f));
        }
        const auto plane = cross(lateral, longitudinal);
        if (std::abs(plane[2]) > 0.001f)
            vehicle.chassisTilt = {-std::atan(plane[1] / plane[2]) / radians,
                                    std::atan(plane[0] / plane[2]) / radians};
    }
    vehicle.suspension.resize(wheels.size());
    const float dt = static_cast<float>(std::clamp(deltaMs, 0., 50.) * 0.001);
    for (size_t i = 0; i < wheels.size(); ++i) {
        auto& wheel = vehicle.suspension[i];
        // Vehicle::UpdatePhysic integrates velocity before position and applies the ground delta afterward.
        const float acceleration = (-settings.springRate * wheel.height) / settings.wheelMass
                                   - settings.damping * wheel.speed - 9.8f;
        wheel.speed += dt * acceleration;
        wheel.height += dt * wheel.speed;
        const float height = ground[i].value_or(wheel.lastGround);
        wheel.height = std::clamp(wheel.height - (height - wheel.lastGround),
                                  -settings.lowerTravel, settings.upperTravel);
        wheel.lastGround = height;
    }
}

void poseCityVehicle(const CityActor& actor, const CityVehiclePose& vehicle,
                     const std::vector<CityVertex>& source, const std::vector<CityWheelRange>& wheels,
                     const std::vector<CityVehicleMorphRange>& morphs, CityVertex* target,
                     const std::vector<float>& wheelOffsets, const std::vector<CityNodePlacement>& nodes)
{
    const auto angle = (vehicle.yaw - authoredPoseYaw(actor.rotationDegrees[2])) * radians;
    const auto s = std::sin(angle), c = std::cos(angle);
    for (const auto& placement : nodes) {
        const auto local = add(placement.sourceOrigin, scale(actor.position, -1));
        placement.node->origin = add(vehicle.position, {c*local[0] - s*local[1], s*local[0] + c*local[1], local[2]});
    }
    for (size_t i = 0; i < source.size(); ++i) {
        const auto local = add(source[i].position, scale(actor.position, -1));
        target[i] = source[i];
        target[i].position = add(vehicle.position, {c*local[0] - s*local[1], s*local[0] + c*local[1], local[2]});
        const auto& normal = source[i].normal;
        target[i].normal = {c*normal[0] - s*normal[1], s*normal[0] + c*normal[1], normal[2]};
        const auto& raw = source[i].reflectionNormal;
        setReflectionNormal(target[i], {c*raw[0] - s*raw[1], s*raw[0] + c*raw[1], raw[2]}, raw[3]);
    }
    for (const auto& range : morphs) {
        const auto& mesh = actor.model.meshes.at(range.mesh);
        const auto& morph = actor.model.morphControllers.at(range.controller);
        auto live = range.bindTransform;
        const auto rotate = [&](const Vec3& v) -> Vec3 { return {c*v[0] - s*v[1], s*v[0] + c*v[1], v[2]}; };
        for (size_t axis = 0; axis < 3; ++axis) live[axis] = rotate(live[axis]);
        live[3] = add(vehicle.position, rotate(add(live[3], scale(actor.position, -1))));
        const auto normals = normalTransform(live);
        // OG-185: a skinned body's current stream is the rest-pose skin over this morph's output.
        std::optional<RetailSkinningOutput> skinned;
        if (range.skin)
            skinned = skinModelVertices(actor.model, actor.skins.at(*range.skin), restSkeleton(actor.model), &vehicle);
        for (size_t i = 0; i < mesh.positions.size(); ++i) {
            auto position = mesh.positions[i];
            auto normal = mesh.normals.empty() ? Vec3{} : mesh.normals[i];
            if (skinned) {
                position = skinned->positions.at(i);
                if (!skinned->normals.empty()) normal = skinned->normals[i];
            } else {
                morphVehicleVertex(actor.model, morph, vehicle, i, position, normal);
            }
            auto& vertex = target[range.firstVertex + i];
            vertex.position = point(live, position);
            vertex.normal = direction(normals, normal);
            setReflectionNormal(vertex, direction(live, normal), vertex.reflectionNormal[3]);
        }
    }
    const auto restYaw = authoredPoseYaw(actor.rotationDegrees[2]) * radians;
    const auto rs = std::sin(restYaw), rc = std::cos(restYaw);
    const auto newYaw = vehicle.yaw * radians;
    const auto ns = std::sin(newYaw), nc = std::cos(newYaw);
    for (size_t wheelIndex = 0; wheelIndex < wheels.size(); ++wheelIndex) {
        const auto& wheel = wheels[wheelIndex];
        const auto turn = wheel.steers ? vehicle.steering * radians : 0;
        const auto ts = std::sin(turn), tc = std::cos(turn);
        const auto roll = static_cast<float>(std::remainder(vehicle.wheelTravel / wheel.radius, 6.283185307179586));
        const auto ws = std::sin(roll), wc = std::cos(roll);
        const auto offset = add(wheel.pivot, scale(actor.position, -1));
        auto pivot = add(vehicle.position, {c*offset[0] - s*offset[1], s*offset[0] + c*offset[1], offset[2]});
        if (!wheelOffsets.empty()) pivot[2] += wheelOffsets.at(wheelIndex);
        for (size_t i = wheel.firstVertex; i < wheel.firstVertex + wheel.vertexCount; ++i) {
            const auto rotate = [&](const Vec3& delta) -> Vec3 {
                const float x = rc*delta[0] + rs*delta[1], y = -rs*delta[0] + rc*delta[1];
                const float rolledY = wc*y - ws*delta[2], rolledZ = ws*y + wc*delta[2];
                const float steeredX = tc*x - ts*rolledY, steeredY = ts*x + tc*rolledY;
                return {nc*steeredX - ns*steeredY, ns*steeredX + nc*steeredY, rolledZ};
            };
            target[i].position = add(pivot, rotate(add(source[i].position, scale(wheel.pivot, -1))));
            target[i].normal = rotate(source[i].normal);
            const auto& raw = source[i].reflectionNormal;
            setReflectionNormal(target[i], rotate({raw[0], raw[1], raw[2]}), raw[3]);
        }
    }
    if (vehicle.chassisTilt != std::array<float, 2>{}) {
        auto angles = authoredPoseRotation(actor.rotationDegrees);
        const auto nominal = placementTransform({}, angles, {1, 1, 1}, vehicle.yaw);
        angles[0] += vehicle.chassisTilt[0];
        angles[1] += vehicle.chassisTilt[1];
        const auto tilted = placementTransform({}, angles, {1, 1, 1}, vehicle.yaw);
        const auto transform = compose(tilted, *inverseTransform(nominal));
        for (size_t i = 0; i < source.size(); ++i) {
            auto& vertex = target[i];
            vertex.position = add(vehicle.position, direction(transform, add(vertex.position, scale(vehicle.position, -1))));
            vertex.normal = direction(transform, vertex.normal);
            setReflectionNormal(vertex, reflectionDirection(transform, vertex.reflectionNormal), vertex.reflectionNormal[3]);
        }
    }
}

void CityPlayback::advancePayphone(const CityOpening& opening, double deltaMs, RetailMission& mission,
                                   RetailMissionHost& missionHost)
{
    if (!opening.payphone || !enteredVehicle || !player || payphoneReached) return;
    const auto& route = *opening.payphone;
    timeAfterEntryMs += deltaMs;
    const auto& position = vehicle && vehicle->occupied ? vehicle->position : player->position;
    // WaitEscape compares the three-dimensional distance against the authored threshold.
    if (!payphoneActive && timeAfterEntryMs >= route.departureDelayMs &&
        retailEscapeReached({position, route.departure}, route.departureRadius)) {
        // MissionClearConditions: ScriptManager::missionClearConditions 0x33e855 (OG-149).
        if (route.clearConditionsOnDeparture) retailMissionClearConditions(mission, missionHost, missionConditions);
        payphoneActive = true;
    }
    if (payphoneActive) {
        const auto offset = add(position, scale(route.destination.position, -1));
        // Script 17 follows the payphone WaitCheckpoint with StopObject(Player) (opcode 99, 0x33a280).
        // OG-180: the caller issues it through the bound travel.stopObject (PlayerTest::Stop 0x301a3c,
        // vulkan.cpp stopCityObject) when payphoneReached turns true.
        payphoneReached = std::sqrt(dot(offset, offset)) < route.destination.radius;
    }
}

RetailPlayerTeleportTarget cityTeleportTarget(const CityCinematicPlacement& target)
{
    if (!target.playerTeleport)
        throw std::logic_error("PlayerTest::teleportTo: " + target.actor + " placement is not a MoveTo(Player) teleport.");
    // The target is a Transformation (marker type 10, or a checkpoint 6 / 13). Its reads:
    RetailPlayerTeleportTarget destination;
    // GetRotation 0x307805: its own rotation field, which Transformation::setRotationEuler 0x307981
    // stored from the authored degrees during LevelObject::Load (quaternion::set(deg * 0.017453292f)).
    constexpr float degrees = 0.017453292f;
    const auto& euler = target.rotationDegrees;
    destination.rotation = retailSceneEulerQuaternion(euler[0] * degrees, euler[1] * degrees, euler[2] * degrees);
    destination.position = target.position; // GetPosition 0x30783d: its stored position
    // GetMatID / GetTriID (Transformation.cpp:74/79): the authored Structs::Marker +72 / +76 that
    // Transformation::Load stored (cityTransformationTriangle, city_assets findObject).
    destination.material = target.targetMaterial;
    destination.triangle = target.targetTriangle;
    return destination;
}

std::optional<size_t> cityNearestRespawnTarget(const std::vector<CityCinematicPlacement>& targets,
                                               const std::array<float, 3>& position)
{
    std::optional<size_t> nearest;
    float best = 0;
    for (size_t i = 0; i < targets.size(); ++i) {
        const auto& other = targets[i].position; // the object's vt+0x30 GetPosition
        const float dx = position[0] - other[0], dy = position[1] - other[1], dz = position[2] - other[2];
        const float xy = dx * dx + dy * dy;
        const float distance = xy + dz * dz;
        if (!nearest || distance < best) {
            nearest = i;
            best = distance;
        }
    }
    return nearest;
}

void CityPlayback::storeTeleportedPlayerFacing()
{
    if (!player) throw std::logic_error("LevelObject::GetFront without a player pose");
    // GetFront 0x31782d: the absolute transformation's second column, negated. The player node is a
    // root node whose rotation is the teleport target's (quaternion::set(0, 0, authored yaw)).
    CityNode node{};
    node.rotation = retailSceneYawQuaternion(poseAuthoredYaw(player->yaw) * 0.017453292f);
    node.scale = {1.f, 1.f, 1.f};
    const auto m = retailSceneRelative(node, true);
    playerFacing = {-m[4], -m[5], -m[6]};
}

namespace {
// The pose yaw of an authored rotation: its Z angle through authoredPoseYaw (OG-659).
float teleportedYaw(const std::array<float, 4>& rotation) { return authoredPoseYaw(retailVehicleToEulerDegree(rotation)[2]); }
}

void CityPlayback::setTeleportedPlayerRotation(const std::array<float, 4>& rotation)
{
    // sceneNode->setRotation(destination->GetRotation()): the pose yaw of the rotation's Z angle.
    if (!player) player = CityPlayerPose{{0, 0, 0}, 0};
    player->yaw = teleportedYaw(rotation);
}

void CityPlayback::setTeleportedPlayerPosition(const std::array<float, 3>& position)
{
    // Character::SetPosition (sceneNode position, body SetXForm). The pose restarts standing: its
    // clip clock and walk state belong to the idle animation ResetPlayerTest has just set (165).
    if (!player) throw std::logic_error("Character::SetPosition before the player rotation");
    *player = CityPlayerPose{position, player->yaw};
}

// OG-313: the heightmap context of a CityTerrain. PhysicAttributes::s_heightmap is the heightmap mesh
// node (CreateNeighborTris 0x31cc69); its arrays are LoadArrays 0x319ed5's; the world is
// PhysicAttributes::s_world (the InitWorld 0x31a951 bounds). The terrain context and the world are
// created at the first PhysicAttributes built on them.
struct CityHeightmapContext {
    CityMesh mesh;
    CityNavigation navigation;
    std::array<float, 3> absoluteTranslationCm{};
    std::unique_ptr<RetailPhysicAttributesWorld> world;
    std::unique_ptr<RetailHeightTerrain> terrain;
    // OG-425: PhysicAttributes::InitWorld 0x31a951's ContactListener / ContactFilter and the CreateStaticBodies
    // bodies of the player car's world (declared after `world`: destroyed first, while the world lives).
    std::unique_ptr<CityVehicleWorld> vehicles;
    // OG-472: cityBindVehicleReleased's observer, kept for `vehicles` when create() makes it later.
    std::function<void(RetailVehicle&)> vehicleReleased;
    void bindVehicleReleased(std::function<void(RetailVehicle&)> released)
    {
        vehicleReleased = std::move(released);
        if (vehicles) vehicles->setVehicleReleased(vehicleReleased);
    }
    // OG-509: cityBindExplosionAnimators' database, kept for `vehicles` when create() makes it later.
    RetailColladaAnimatorDatabase* explosionAnimators = nullptr;
    void bindExplosionAnimators(RetailColladaAnimatorDatabase* database)
    {
        if (database == explosionAnimators) return;
        explosionAnimators = database;
        if (vehicles) vehicles->setExplosionAnimators(explosionAnimators);
    }

    // OG-340: both accessors create the pair, so neither depends on the other having run first. The
    // PhysicAttributes ctor reads both in one argument list, whose evaluation order is unspecified: MSVC
    // read the world first, before the terrain accessor had created it, and the controller kept a
    // reference to a NULL b2World (b2World::InRange access violation at the first local cliff).
    RetailHeightTerrain& heightTerrain()
    {
        create();
        return *terrain;
    }
    b2World& physicAttributesWorld()
    {
        create();
        return world->world();
    }
    CityVehicleWorld& vehicleWorld()
    {
        create();
        return *vehicles;
    }

  private:
    void create()
    {
        if (!terrain) {
            world = std::make_unique<RetailPhysicAttributesWorld>();
            // OG-425: InitWorld before the world's first body (the ground), as GS3DStuff::load does.
            vehicles = std::make_unique<CityVehicleWorld>();
            vehicles->setVehicleReleased(vehicleReleased);
            vehicles->setExplosionAnimators(explosionAnimators);
            world->initWorld(vehicles->listener(), vehicles->filter());
            terrain = std::make_unique<RetailHeightTerrain>(mesh, navigation, absoluteTranslationCm);
        }
    }
};

// OG-485: the CityPlayback Characters' persistent bodies (CityPlayback::characterBodies; VEHICLE.md "OG-485"). Each
// Entry is the Character as its body's CityCharacterBody::CharacterBodyHost reaches it: the player ("Player"), a fight
// opponent (its level name) or the payphone attacker ("payphone:" + its level name). `synced` is the pose XY its body last agreed
// with (a placement or a readback): a pose another owner moved since is that owner's Character::SetPosition 0x2f2c61,
// which places the body (SetXForm, Refilter) before the body is read or stepped again.
struct CityCharacterBodies {
    struct Entry final : CityCharacterBody::CharacterBodyHost {
        CityCharacterBodies* owner = nullptr;
        std::string name;
        bool player = false, payphone = false;
        // OG-442: a SpawnPoint pedestrian (its slot; CityPlayback::pedestrian resolves its pose and NPC words).
        std::optional<size_t> pedestrian;
        std::optional<std::array<float, 2>> synced;
        RetailPhysicsZBounds box{0, 0};
        bool updated = false; // this NPC::Update read its body (cityNpcBodyUpdate)
        // OG-644: the player's PhysicAttributes, whose jump state `body` borrows (NULL: an NPC's body has its own).
        std::shared_ptr<CityPlayerPhysicAttributes> attributes;
        std::unique_ptr<CityCharacterBody> body;
        CityPlayerPose* pose() const;
        // Character::SetPosition of a moved pose (no-op without a body or while its collisions are removed).
        void sync();
        // Character::updatePosition 0x2f42cd: the pose XY is the body's; Z and the ground triangle are the height
        // under it (PhysicAttributes::GetHeight on CityRender's ground; kept off it).
        void readBack();
        std::array<float, 3> front() override;
        std::array<float, 3> right() override;
        bool dying() override;
        bool dead() override;
        std::int32_t health() override;
        void hitByCar(std::int32_t direction, float amount, RetailVehicle& vehicle) override;
        void setTarget(RetailVehicle& vehicle) override;
        void lockPlayerControls() override;
        void killedByPlayerVehicle() override;
        std::uint32_t playerCarState372() override;
        std::int32_t npcCategory428() override;
        bool npcHasPathToFollow() override;
        std::uint32_t npcFlags356() override;
        std::array<float, 3> position() override;
        std::array<float, 3> destination() override;
        void setDestination(const std::array<float, 3>& point, std::int32_t limitCm) override;
        void runToLocation(const std::array<float, 3>& point) override;
        void beforePhysics(CityCharacterBody&) override;
        void afterPhysics(CityCharacterBody&) override;
    };
    // Declared first: the bodies go before the world that holds them.
    std::shared_ptr<CityHeightmapContext> context;
    CityPlayback* playback = nullptr;
    const CityOpening* opening = nullptr;
    const CityTerrain* terrain = nullptr;
    std::unique_ptr<Entry> player;
    std::map<std::string, std::unique_ptr<Entry>> npcs;
    std::set<std::string> released; // NPC::Update's dead release: no body again for that Character
    // OG-442: the SpawnPoint pedestrians' bodies by slot (from their spawn's initPhysic to their despawn's cleanPhysic).
    std::map<size_t, std::unique_ptr<Entry>> pedestrians;
    Entry* find(const std::string& key) const
    {
        if (key == "Player") return player.get();
        const auto found = npcs.find(key);
        if (found != npcs.end()) return found->second.get();
        // OG-489: a SpawnPoint pedestrian's entry by its name ("pedestrian:<slot>").
        for (const auto& [slot, e] : pedestrians)
            if (e->name == key) return e.get();
        return nullptr;
    }
};

// OG-463: PlayerTest::getVehicle 0x301231 over one CityPlayback: the CityPlayback car's Vehicle while the renderer's
// PlayerTest answers it (CityPlayback::playerHoldsCar; the occupancy without one). OG-487: also the car a fight NPC's
// NPC::SetTarget of a car compares (the player's held car is the player's token to MeleeNpc).
RetailVehicle* cityPlayerHeldVehicle(CityPlayback& playback)
{
    if (!playback.vehicle) return nullptr;
    const bool holds = playback.playerHoldsCar ? playback.playerHoldsCar() : playback.vehicle->occupied;
    return holds && playback.vehicle->physics ? &playback.vehicle->physics->vehicle() : nullptr;
}

// OG-463: PlayerTest as the session's AIManager controllers read it, over one CityPlayback: GetPlayer() names the
// playback's player, +240 & 0x400 is the seat (the car's occupancy, as MeleeNpc's), getVehicle 0x301231 the CityPlayback
// car's Vehicle while the renderer's PlayerTest answers it (cityPlayerHeldVehicle).
struct CityPlaybackAiPlayer final : CityAiManager::Player {
    explicit CityPlaybackAiPlayer(CityPlayback& p) : playback(p) {}
    bool exists() override { return playback.player.has_value(); }
    bool seated() override { return playback.vehicle && playback.vehicle->occupied; }
    RetailVehicle* vehicle() override { return cityPlayerHeldVehicle(playback); }
    // OG-499: the CityPlayback player pose (MeleeNpc's player position).
    std::optional<std::array<float, 3>> position() override
    {
        if (!playback.player) return std::nullopt;
        auto position = playback.player->position;
        position[2] += playback.playerCombat.rootHeight156; // vt+0x30: the scene node (OG-668)
        return position;
    }
    // OG-531: PlayerTest +312 / +368 / +372 (the native PlayerTest's words: CityPlayback::playerObjectWord /
    // playerCarState372).
    RetailLevelObject* object312() override { return word(false, "PlayerTest +312"); }
    RetailLevelObject* object368() override { return word(true, "PlayerTest +368"); }
    bool carState372() override
    {
        if (!playback.playerCarState372)
            throw std::logic_error("OG-531: PlayerTest +372 read by the AIManager without the native PlayerTest.");
        return playback.playerCarState372() != 0;
    }
    RetailLevelObject* word(bool moveToTarget, const char* callee)
    {
        if (!playback.playerObjectWord)
            throw std::logic_error(std::string("OG-531: ") + callee + " read by the AIManager without the native PlayerTest.");
        return playback.playerObjectWord(moveToTarget);
    }
    CityPlayback& playback;
};

// OG-425: the CityPlayback car's original Vehicle. The pose words drive() wrote last frame tell another owner's
// changes apart: a moved pose is a placement (SetRotation / SetPosition / Stop / PhysicAttributes::Init), a zeroed
// speed Vehicle::Stop 0x309ead, a changed health or deformation another owner's damage or repair.
void CityPlayback::pushVehiclePose(const CityActor& actor, const CityTerrain& terrain, CityVehiclePose& car)
{
    if (!terrain.heightmap)
        throw std::runtime_error("unbound: Vehicle::UpdatePhysic 0x30d6c9 (the terrain has no retail heightmap: "
                                 "PhysicAttributes::s_world / s_heightmap)");
    if (!actor.vehicleRecord)
        throw std::runtime_error("unbound: Vehicle::Load 0x30ff41 (the vehicle actor " + actor.name +
                                 " has no Structs::Car record)");
    const auto ground = [&]() -> std::optional<CityNavigation::TriangleRef> {
        if (car.groundTriangle && *car.groundTriangle < terrain.groundNavigation.size())
            return terrain.groundNavigation[*car.groundTriangle];
        return std::nullopt;
    };
    if (!car.physics || car.physicsContext != terrain.heightmap) {
        loadVehiclePhysics(actor, terrain, car, ground());
    } else if (car.physicsSync) {
        const auto& sync = *car.physicsSync;
        if (car.position != sync.position || car.yaw != sync.yaw)
            car.physics->teleport(car.position, car.yaw, ground());
        else if (car.speed == 0 && sync.speed != 0)
            car.physics->stop();
        else if (car.speed != sync.speed)
            throw std::logic_error("OG-425: another owner set the player car's speed to " + std::to_string(car.speed) +
                                   " cm/s; the original Vehicle has no speed setter (only Stop).");
        if (car.health != sync.health) car.physics->setHealth(car.health);
        if (car.frontDeformation != sync.frontDeformation || car.rearDeformation != sync.rearDeformation)
            car.physics->setDeformation({car.frontDeformation, car.rearDeformation});
    }
}

void CityPlayback::stepVehiclePhysics(const CityActor& actor, const CityTerrain& terrain, CityVehiclePose& car,
                                      std::array<float, 2> input, double deltaMs)
{
    pushVehiclePose(actor, terrain, car);
    auto& context = *terrain.heightmap;
    auto& physics = *car.physics;
    physics.setDriving(car.occupied);
    CityVehicleStatistics statistics;
    statistics.distanceDriven = drivenCentimeters;
    statistics.driftDistance = driftDistance;
    statistics.jumpDistance = jumpDistance;
    statistics.longestJumpMeters = longestJumpMeters;
    statistics.jumpMask = visitedJumpRamps;
    statistics.highestSpeedKmh = highestVehicleSpeedKmh;
    statistics.peakDamage = car.peakCollisionDamage;
    const auto callees = worldCallees();
    // OG-463: the world's cars reach the session's AIManager (their controllers, EvNPCVehicle's WantedLevelManager)
    // with this playback as PlayerTest.
    context.vehicleWorld().bindAi(aiManager());
    CityPlaybackAiPlayer aiPlayer(*this);
    CityAiManager::PlayerScope aiScope(*ai, aiPlayer);
    const auto frame = physics.advance(deltaMs, car.occupied ? input[1] : 0.f, car.occupied ? input[0] : 0.f,
                                       callees, statistics);
    drivenCentimeters = statistics.distanceDriven;
    drivenKilometers += statistics.kilometers;
    driftDistance = statistics.driftDistance;
    jumpDistance = statistics.jumpDistance;
    longestJumpMeters = statistics.longestJumpMeters;
    finishedDrifts.insert(finishedDrifts.end(), statistics.drifts.begin(), statistics.drifts.end());
    visitedJumpRamps = statistics.jumpMask;
    highestVehicleSpeedKmh = statistics.highestSpeedKmh;
    car.peakCollisionDamage = statistics.peakDamage;
    destroyedVehicles += statistics.destroyedVehicles;
    readVehicleFrame(terrain, car, frame, deltaMs);
}

void CityPlayback::readVehicleFrame(const CityTerrain& terrain, CityVehiclePose& car, const CityVehicleFrame& frame,
                                    double deltaMs)
{
    auto& physics = *car.physics;
    // The wheel meshes roll with the travel, backwards in reverse (frame.speed is signed by getVelDirec).
    car.wheelTravel += frame.speed * std::clamp(deltaMs, 0., 250.) * 0.001;
    car.position = frame.position;
    car.yaw = frame.yawDegrees;
    car.speed = frame.speed;
    car.steering = frame.steeringDegrees;
    car.gear = frame.gear;
    car.health = frame.health;
    car.airborne = frame.airborne;
    car.explosionFinished = car.explosionFinished || frame.explosionFinished; // OG-434: Vehicle +901
    if (const auto selected = physics.groundTriangle()) {
        const auto& index = terrain.groundNavigation;
        const auto found = std::find_if(index.begin(), index.end(), [&](const CityNavigation::TriangleRef& ref) {
            return ref.buffer == selected->buffer && ref.indexOffset == selected->indexOffset;
        });
        if (found != index.end()) car.groundTriangle = static_cast<size_t>(found - index.begin());
    }
    const auto deformation = physics.deformation();
    car.frontDeformation = deformation[0];
    car.rearDeformation = deformation[1];
    car.physicsSync = CityVehiclePose::PhysicsSync{car.position, car.yaw, car.speed, car.health,
                                                   car.frontDeformation, car.rearDeformation};
}

// OG-602: the creation of the CityPlayback car's Vehicle (CityVehiclePhysics, Vehicle::Load 0x30ff41), which
// stepVehiclePhysics ran inline before. CityRender creates it at the car's first step, or when PlayerTest::moveTo first
// reads the car's door dummies (playerCarVehicle): the original's Vehicle exists from its Load.
void CityPlayback::loadVehiclePhysics(const CityActor& actor, const CityTerrain& terrain, CityVehiclePose& car,
                                      std::optional<CityNavigation::TriangleRef> ground)
{
    auto& context = *terrain.heightmap;
    car.physics.reset();
    auto& world = context.physicAttributesWorld();
    context.vehicleWorld().createStaticBodies(world, terrain.staticBodies);
    car.physicsContext = terrain.heightmap;
    car.physics = std::make_shared<CityVehiclePhysics>(actor, *actor.vehicleRecord, context.heightTerrain(),
                                                       context.navigation, world,
                                                       context.vehicleWorld(), car.position, car.yaw, ground,
                                                       car.health);
    car.physics->setDeformation({car.frontDeformation, car.rearDeformation});
    // OG-604: the car button reads both door dummies (CDrivingControlHandler::onEvent 0x32dcf6 / 0x32e15e, no NULL
    // test). A model without one is reported here, at Vehicle::Load, before a press reaches the NULL door.
    if (!cityOg527LegacyExit() &&
        (!retailDrivingDoorNode(car.physics->vehicle(), true) || !retailDrivingDoorNode(car.physics->vehicle(), false))) {
        ++doorlessVehicleLoads;
        std::cerr << "OG-604: the player car " << actor.name << " has no dummy_door_front_"
                  << (retailDrivingDoorNode(car.physics->vehicle(), true) ? "right" : "left")
                  << "-node: its car button's Vehicle::canGoToPoint reads a NULL door (the original crashes).\n";
    }
}

namespace {
std::optional<CityNavigation::TriangleRef> cityGroundRef(const CityTerrain& terrain, std::optional<size_t> triangle)
{
    if (triangle && *triangle < terrain.groundNavigation.size()) return terrain.groundNavigation[*triangle];
    return std::nullopt;
}

std::optional<size_t> cityGroundIndex(const CityTerrain& terrain, const CityVehiclePhysics& physics)
{
    const auto selected = physics.groundTriangle();
    if (!selected) return std::nullopt;
    const auto& index = terrain.groundNavigation;
    const auto found = std::find_if(index.begin(), index.end(), [&](const CityNavigation::TriangleRef& ref) {
        return ref.buffer == selected->buffer && ref.indexOffset == selected->indexOffset;
    });
    if (found == index.end()) return std::nullopt;
    return static_cast<size_t>(found - index.begin());
}
} // namespace

// OG-435: a CityRender car's Vehicle joins its terrain's world as the CityPlayback car's does (stepVehiclePhysics):
// the CreateStaticBodies bodies first, then Vehicle::Load with the car's Structs::Car record (enabled: CreateBody).
void CityVehicleBody::attach(const CityActor& actor, const CityTerrain& terrain, const std::array<float, 3>& position,
                             float yaw, std::optional<size_t> groundTriangle, bool following,
                             std::optional<int32_t> health)
{
    if (physics && context == terrain.heightmap) {
        physics->setFollowing(following);
        return;
    }
    if (!terrain.heightmap)
        throw std::runtime_error("unbound: Vehicle::CreateBody 0x30fac9 (the terrain has no retail heightmap: "
                                 "PhysicAttributes::s_world)");
    if (!actor.vehicleRecord)
        throw std::runtime_error("unbound: Vehicle::Load 0x30ff41 (the vehicle actor " + actor.name +
                                 " has no Structs::Car record)");
    physics.reset();
    auto& world = *terrain.heightmap;
    auto& b2 = world.physicAttributesWorld();
    world.vehicleWorld().createStaticBodies(b2, terrain.staticBodies);
    context = terrain.heightmap;
    // Vehicle::Load's health is the record's (CityPlayback::spawnVehicle's CityActor::vehicleHealth).
    if (!health && !actor.vehicleHealth)
        throw std::runtime_error("unbound: Vehicle::Load 0x30ff41 health (the vehicle actor " + actor.name +
                                 " has no record health)");
    const auto loaded = health ? *health : *actor.vehicleHealth;
    physics = std::make_shared<CityVehiclePhysics>(actor, *actor.vehicleRecord, world.heightTerrain(), world.navigation,
                                                   b2, world.vehicleWorld(), position, yaw,
                                                   cityGroundRef(terrain, groundTriangle), loaded);
    physics->setFollowing(following);
    // OG-509: a car that is not the CityPlayback car runs its own Vehicle::Update dead timer and explode.
    physics->setOwnsExplosion(true);
}

bool CityVehicleBody::moverFrame(const CityTerrain& terrain, std::array<float, 3>& position, float& yaw,
                                 std::optional<size_t>& groundTriangle)
{
    if (!physics) return true;
    const bool moves = physics->following() && !physics->held();
    if (moves && !physics->resynchronize()) return true;
    const auto f = physics->frame();
    position = f.position;
    yaw = f.yawDegrees;
    if (const auto ground = cityGroundIndex(terrain, *physics)) groundTriangle = ground;
    return moves;
}

bool CityVehicleBody::follow(const CityTerrain& terrain, std::array<float, 3>& position, float& yaw,
                             std::optional<size_t>& groundTriangle, double deltaMs)
{
    if (!physics || !physics->following()) return false;
    if (physics->follow(position, yaw, deltaMs, cityGroundRef(terrain, groundTriangle))) return true;
    moverFrame(terrain, position, yaw, groundTriangle);
    return false;
}

CityVehicleFrame CityVehicleBody::frame() const
{
    if (!physics) throw std::logic_error("OG-435: CityVehicleBody::frame of a car without a Vehicle.");
    return physics->frame();
}

bool CityVehicleBody::spawn(const CityActor& actor, const CityTerrain& terrain, const std::array<float, 3>& position,
                            float yaw, std::optional<size_t> groundTriangle, int32_t groupType, CityPlayback& playback,
                            const CityOpening& opening)
{
    // SpawnPoint::spawn 0x3067d5: OnSpawn (Vehicle::init -> CreateBody), SetRotation / SetPosition, PhysicAttributes::
    // Init (0x3068d2) on the spawn point's ground triangle, then the node+672 pose (0x30696c..0x306996).
    if (physics) throw std::logic_error("OG-469: SpawnPoint::spawn of a car slot that already holds a Vehicle.");
    attach(actor, terrain, position, yaw, groundTriangle, false);
    // OG-509: SpawnPoint::spawn's tail (0x306904..0x306916): GetMetatype, then LevelObject +28 delete[]: the
    // spawned car is unnamed (Vehicle::Update's fade after its explosion, 0x313b1e, reads that). The AI part below
    // reads no name.
    physics->releaseName();
    if (groupType == 11) return false; // cmp #0xb at 0x3069a6: a parked car gets no AI
    if (groupType != 3)
        throw std::logic_error("OG-469: SpawnPoint::spawn of a car in group " + std::to_string(groupType) +
                               " (only the car groups 3 and 11 spawn Vehicles).");
    const bool cop = physics->vehicle().kind240() == 3;
    if (cop && cityOg531NoCopCarAi()) {
        // The OG-531 review diagnostic: the OG-435 follower (the native stand-in pursuit), as before OG-531.
        physics->setFollowing(true);
        return false;
    }
    if (!playback.random48)
        throw std::logic_error("OG-469: AIManager::addAI(vehicle, 0) 0x3069ba draws GetNextRandomPos' lrand48 without the "
                               "application stream.");
    playback.bindAiWorld(terrain); // OG-463: the session's AIManager
    CityPlayback::AiScope scope(playback, opening, terrain);
    // OG-531: a CopVehicleController's pursuit targets GetPlayer() + 4 (or his car); the AIManager's player LevelObject
    // takes the player's scene node and pose (updateCitySpawns places it every frame).
    if (cop && playback.player) physics->adoptPlayerScene(openingPlayer(opening), playback.player->position);
    physics->spawnTraffic(*playback.random48); // setSpeed 0x3069ac, addAI(vehicle, 0) 0x3069ba (kind 3: 0x340398)
    return true;
}

// The player's PhysicAttributes: one PhysicInfo, no supplied body (the RetailActorPhysics owned controller's
// construction) and its jump state +0x34..+0x74 (OG-644), whose live owner is PlayerTest's Box2DUserInfo. It keeps its
// heightmap context alive.
struct CityPlayerPhysicAttributes {
    std::shared_ptr<CityHeightmapContext> context;
    RetailJumpController jump;
    RetailHeightController info;

    explicit CityPlayerPhysicAttributes(std::shared_ptr<CityHeightmapContext> heightmap)
        : context(std::move(heightmap)), jump(context->vehicleWorld().playerPhysicsOwner()),
          info(context->heightTerrain(), context->physicAttributesWorld(), 1, nullptr, &jump)
    {
    }
};

void CityTerrain::bindHeightmap(const CityMesh& mesh, const CityNavigation& navigation,
                                const std::array<float, 3>& absoluteTranslationCm)
{
    auto context = std::make_shared<CityHeightmapContext>();
    context->mesh.name = mesh.name;
    context->mesh.positions = mesh.positions;
    context->mesh.buffers = mesh.buffers;
    context->navigation = navigation;
    context->absoluteTranslationCm = absoluteTranslationCm;
    heightmap = std::move(context);
}

// The ground index (CityTerrain::groundNavigation) of the heightmap triangle a PhysicInfo selected.
static size_t cityGroundIndexOf(const CityTerrain& terrain, const CityNavigation::TriangleRef& selected,
                                const char* callee)
{
    const auto& index = terrain.groundNavigation;
    for (size_t i = 0; i < index.size(); ++i)
        if (index[i].buffer == selected.buffer && index[i].indexOffset == selected.indexOffset)
            return i;
    throw std::logic_error(std::string(callee) + " selected a heightmap triangle " + std::to_string(selected.buffer) +
                           "/" + std::to_string(selected.indexOffset) + " outside the terrain's ground index");
}

void CityPlayback::initTeleportedPlayerPhysics(const CityTerrain& terrain, uint16_t material, uint16_t triangle,
                                               const std::array<float, 3>& position)
{
    // PhysicAttributes::Init 0x3200f9(material, triangle, position) on the player's PhysicAttributes:
    // RetailHeightController::init (OG-197), which selects that s_heightmap triangle (a triangle the
    // heightmap does not have is rejected), its vertices, normal and the cached position, then
    // UpdateEdgesCollisions(0). Init writes no position: the pose keeps the one Character::SetPosition
    // gave it (OG-313: the vulkan-era duplicate also moved the pose onto the ground height).
    if (!player) throw std::logic_error("PhysicAttributes::Init before Character::SetPosition");
    if (!terrain.heightmap)
        throw std::runtime_error("unbound: PhysicAttributes::Init 0x3200f9 (the terrain has no retail heightmap)");
    if (!playerPhysicAttributes || playerPhysicAttributes->context != terrain.heightmap)
        playerPhysicAttributes = std::make_shared<CityPlayerPhysicAttributes>(terrain.heightmap);
    auto& info = playerPhysicAttributes->info;
    info.init(material, triangle, position);
    // The pose's ground index is that of the selected heightmap triangle.
    player->groundTriangle = cityGroundIndexOf(terrain, info.state(0).triangle, "PhysicAttributes::Init");
    player->physicInfoInit = true;
}

void CityPlayback::updatePlayerFloor(const CityTerrain& terrain)
{
    // OG-324: PlayerTest::Update 0x304ec9 runs every game frame before ScriptManager::update (GSGameplay,
    // STATE_MACHINE.md). At 0x304f92 it tests movementFlags bit 0x800 (PlayerTest::hideMesh 0x300d85,
    // set by startDriving 0x303ab9, cleared by showMesh 0x301595 in stopDriving 0x304701): set, the
    // hidden-mesh branch skips the floor; clear, the on-foot branch (0x305104) always reaches it after
    // updateAnim (0x30539a), dead or alive, in a cinematic or not. The playback's mirror of bit 0x800
    // is its occupied car (drive() occupies it at the entry press, CityPlayerCarHost::vehicleStopDriving
    // and the exit leave it), and the seated player has no pose of his own there.
    // The floor continuation 0x30539e..0x3053ee (ACTOR_FLOOR.md, updateRetailActorFloor):
    //   0x30539e / 0x3053a8: GetPosition() twice (the cached absolute position: the pose);
    //   0x3053bc: floor = PhysicAttributes::GetHeight 0x31ff49(position, 0, false);
    //   0x3053c4: Character +0xa4 = floor (the retained floor; no playback reader);
    //   0x3053d0..0x3053e2: setPosition(x, y, floor + the animation root height), then
    //   updateAbsolutePosition(false) (0x3053ee).
    // The playback places the pose on the floor and keeps Bip01 inside the skeleton above it
    // (cameraClipRootHeight), which is the original's floor + root height with the root's local
    // translation zeroed (RetailAnimation advance), so the pose's Z is the floor itself.
    // Before the first Init (no PhysicAttributes) and on a pose a vulkan-era placement rebuilt without
    // Init (physicInfoInit false) the PhysicInfo does not describe the pose: the floor is not queried and
    // those placements' own ground snap (CityTerrain::groundContact) stands. walk() moves a pose Init
    // seeded without rebuilding it, so the next frame's GetHeight follows the walked position.
    // OG-504: FPSCamera::enter's hideMesh sets bit 0x800 on foot too (sniping): the same hidden-mesh branch.
    if (!player || !player->physicInfoInit || (vehicle && vehicle->occupied) || playerMeshHidden()) return;
    if (!playerPhysicAttributes || playerPhysicAttributes->context != terrain.heightmap)
        throw std::logic_error("PlayerTest::Update 0x3053bc: the pose PhysicAttributes::Init seeded has no PhysicAttributes "
                               "on this terrain's heightmap");
    auto& info = playerPhysicAttributes->info;
    const auto saved = player->position;
    const RetailHeightPoint query{player->position[0], player->position[1], player->position[2]};
    const float floor = info.height(query, 0, false);
    player->position = {saved[0], saved[1], floor};
    // GetHeight may select a neighbour triangle (PhysicInfo +0x4/+0x0/+0x8); the pose's ground index
    // follows the selection as Init's does.
    player->groundTriangle = cityGroundIndexOf(terrain, info.state(0).triangle, "PhysicAttributes::GetHeight 0x31ff49");
    // OG-644: GetHeight's jump part may have answered the ramp's height; the ground stays the selected triangle's.
    player->ramp.reset();
    if (const auto& jump = playerPhysicAttributes->jump; jump.state().enabled && jump.ownerState().currentJumpState == 1)
        if (const auto& [a, b, c] = terrain.ground.at(*player->groundTriangle);
            const auto ground = cityTriangleHeight(a, b, c, player->position))
            if (floor > *ground) player->ramp = CityPlayerPose::Ramp{floor, *ground};
}

float CityPlayback::playerPhysicHeight(const CityTerrain& terrain, const std::array<float, 3>& position)
{
    if (!player || !playerPhysicAttributes || playerPhysicAttributes->context != terrain.heightmap)
        throw std::logic_error("OG-604: PhysicAttributes::GetHeight 0x31ff49 on the player before its PhysicAttributes::Init.");
    auto& info = playerPhysicAttributes->info;
    const float height = info.height(RetailHeightPoint{position[0], position[1], position[2]}, 0, false);
    player->groundTriangle = cityGroundIndexOf(terrain, info.state(0).triangle, "PhysicAttributes::GetHeight 0x31ff49");
    return height;
}

std::uint16_t CityPlayback::sidewalkMaterial(const CityTerrain& terrain) const
{
    if (!terrain.heightmap)
        throw std::runtime_error("unbound: PhysicAttributes::MATERIAL_TYPE_SIDEWALK (GOT 0x970; the terrain has no retail "
                                 "heightmap)");
    // PhysicAttributes::MATERIAL_TYPE_SIDEWALK (GOT 0x970, ldrh at 0x32e226): LoadArrays' value, the heightmap's
    // sidewalk buffer.
    return static_cast<std::uint16_t>(
        terrain.heightmap->navigation.materialBuffers[static_cast<size_t>(CityNavigation::Material::sidewalk)]);
}

std::array<float, 3> CityPlayback::randomDestination(const CityTerrain& terrain, std::uint16_t material,
                                                     std::uint16_t& triangle, const std::array<float, 3>& position,
                                                     float minimum, float maximum)
{
    if (!terrain.heightmap)
        throw std::runtime_error("unbound: PhysicAttributes::GetRandomDestination 0x31aa5d (the terrain has no retail "
                                 "heightmap)");
    if (!random48)
        throw std::logic_error("OG-604: PhysicAttributes::GetRandomDestination 0x31aa5d without the application "
                               "RetailRandom48 stream.");
    struct Source final : RetailRandomPositionSource {
        RetailRandom48& random;
        explicit Source(RetailRandom48& r) : random(r) {}
        std::int32_t lrand48() override { return static_cast<std::int32_t>(random.lrand48()); }
    } source{*random48};
    RetailRandomPosition random(terrain.heightmap->heightTerrain(), source);
    const auto point = random.randomDestination(material, triangle, RetailHeightPoint{position[0], position[1], position[2]},
                                                minimum, maximum);
    return {point[0], point[1], point[2]};
}

const RetailHeightState* CityPlayback::playerPhysicInfo() const
{
    return playerPhysicAttributes ? &playerPhysicAttributes->info.state(0) : nullptr;
}

const RetailHeightController* CityPlayback::playerPhysicAttributesController() const
{
    return playerPhysicAttributes ? &playerPhysicAttributes->info : nullptr;
}

// ===========================================================================
// OG-415: the original NPC melee AI over CityPlayback. NPC::Update 0x2ffe0d's attack branch (0x300206: the combat
// SFX, then NPC::attackTarget() 0x2ff5d1), its isDown get-up (0x2ffeb8: 164 after 2999 ms) and animation step
// (0x2fff0c: Character::updateAnimation, then NPC::switchAnim), over the ported functions: NPC::attackTarget()
// (retailNpcAttackCurrentTarget), NPC::attackTarget(LevelObject*) 0x2fe339 (retailNpcAttackTarget), triggerCombatSFX
// 0x2fe615, Character::attack / punch / kick / switchAnimation / goToCombatIdle / isTargetInRange / runToTarget /
// turnTowardTarget, Character::setAnimation's guards and commit (selectRetailAnimation) and Character::punched
// 0x2f6c45 (retailCharacterPunched). The punch contact is Character::punch's own query, in the attack call's frame:
// isTargetInRange(Fists range, Fists cone) (0x2f72f8), the victim test, then the victim's Character::punched
// (0x2f73c2). Deviations and open items: COMBAT.md OG-415.
// ===========================================================================
// OG-422: GS3DStuff::s_bulletManager in CityPlayback: BulletTraceManager's records (RetailBulletTraceManager), its
// lrand48 the application stream (PlayBulletTrace 0x2f083d draws one per trace). OG-431: its impact scenes and the
// driver its render reaches are CityRender's (`view`, CityPlayback::bulletTraceView: city_combat_draw.h, the
// RetailBulletTraceSceneHost body the session shares); without a renderer the impact calls are recorded only (the
// tests) and render throws.
struct CityBulletTraces final : RetailBulletTraceHost {
    CityBulletTraces() : manager(*this) {}
    CityBulletTraces(const CityBulletTraces&) = delete;
    CityBulletTraces& operator=(const CityBulletTraces&) = delete;

    std::int32_t traceRand48() override
    {
        if (!random) throw std::logic_error("BulletTraceManager::PlayBulletTrace 0x2f083d: no application lrand48.");
        return static_cast<std::int32_t>(random->lrand48());
    }
    void impactSetVisible(std::size_t i, bool visible) override
    {
        impacts.at(i).visible = visible;
        if (view) view->impactSetVisible(i, visible);
    }
    void impactSetPosition(std::size_t i, const RetailEffectPoint& position) override
    {
        impacts.at(i).position = position;
        if (view) view->impactSetPosition(i, position);
    }
    void impactSetRotation(std::size_t i, const RetailActorHeadingQuaternion& rotation) override
    {
        impacts.at(i).rotation = rotation;
        if (view) view->impactSetRotation(i, rotation);
    }
    void impactUpdateAbsolutePosition(std::size_t i, bool recursive) override
    {
        ++impacts.at(i).absoluteUpdates;
        if (view) view->impactUpdateAbsolutePosition(i, recursive);
    }
    bool impactRestartTimeline(std::size_t i) override
    {
        ++impacts.at(i).restarts;
        return view ? view->impactRestartTimeline(i) : true;
    }
    RetailEffectPoint cameraAbsolutePosition() override { return rendered().cameraAbsolutePosition(); }
    void setMaterialAndIdentity() override { rendered().setMaterialAndIdentity(); }
    void drawTriangles(const std::array<RetailBulletTraceVertex, 24>& vertices, const std::array<std::uint16_t, 24>& indices,
                       std::uint32_t vertexCount, std::uint32_t primitiveCount) override
    {
        rendered().drawTriangles(vertices, indices, vertexCount, primitiveCount);
    }

    // OnAnimate 0x2f064d's calls on impact i as they were made (the last values; the counts of the calls).
    struct Impact {
        std::optional<RetailEffectPoint> position;
        std::optional<RetailActorHeadingQuaternion> rotation;
        bool visible = false;
        uint32_t absoluteUpdates = 0, restarts = 0;
    };
    RetailRandom48* random = nullptr;
    RetailBulletTraceHost* view = nullptr;
    std::int32_t culling = 1; // the manager node's +0x120 word (the ISceneNode ctor's EAC_BOX)
    std::array<Impact, 8> impacts;
    RetailBulletTraceManager manager;

private:
    RetailBulletTraceHost& rendered()
    {
        if (!view) throw std::logic_error("BulletTraceManager::render 0x2f09c5 has no CityRender consumer.");
        return *view;
    }
};

namespace {
using MeleeObject = RetailCombatObject;

[[noreturn]] void meleeUnported(const char* what)
{
    throw std::logic_error(std::string("unported in the CityPlayback melee AI: ") + what);
}

// The city pose yaw (degrees; the front is (sin yaw, -cos yaw)) as the original scene rotation, and back. Front and
// Right are the negated second and first rows of the rotation's matrix (retailSceneRelative), as Character::GetFront
// / GetRight read them.
RetailSceneMatrix meleeMatrix(const RetailActorHeadingQuaternion& rotation)
{
    CityNode node{};
    node.parent = -1;
    node.translation = {0, 0, 0};
    node.rotation = rotation;
    node.scale = {1, 1, 1};
    return retailSceneRelative(node);
}
RetailCombatPoint meleeFront(const RetailActorHeadingQuaternion& rotation)
{
    const auto m = meleeMatrix(rotation);
    return {-m[4], -m[5], -m[6]};
}
RetailCombatPoint meleeRight(const RetailActorHeadingQuaternion& rotation)
{
    const auto m = meleeMatrix(rotation);
    return {-m[0], -m[1], -m[2]};
}
RetailActorHeadingQuaternion meleeRotation(float yawDegrees)
{
    // The Euler yaw's sign that turns the identity front (0, -1, 0) to the city's (sin yaw, -cos yaw).
    static const float sign = meleeFront(retailSceneYawQuaternion(1.5707964f))[0] > 0 ? 1.f : -1.f;
    return retailSceneYawQuaternion(sign * yawDegrees * 0.017453292519943295f);
}
float meleeYaw(const RetailActorHeadingQuaternion& rotation)
{
    const auto front = meleeFront(rotation);
    return float(std::atan2(front[0], -front[1]) / radians);
}

// The Bip01-node root speed of a locomotion clip (cm/s): the run / walk root motion the original body follows.
float meleeRootSpeed(const CityAnimationClip& clip)
{
    for (const auto& channel : clip.channels) {
        if (channel.transform != CityAnimationTransform::translation || channel.target != "Bip01-node") continue;
        const auto first = sampleRetailAnimationChannel(channel, 0);
        const auto last = sampleRetailAnimationChannel(channel, int32_t(clip.durationMs));
        const auto speed = std::hypot(last[0] - first[0], last[1] - first[1]) * 1000 / clip.durationMs;
        if (std::isfinite(speed) && speed > 0) return float(speed);
    }
    throw std::runtime_error("Missing retail locomotion root motion for " + clip.name);
}

// One Character the melee AI reaches: the player, the payphone attacker or a fight opponent. OG-489: or a SpawnPoint
// pedestrian (its slot; its name is its body's, "pedestrian:<slot>").
struct MeleeBody {
    CityMeleeState* melee = nullptr;
    CityPlayerPose* pose = nullptr;
    int32_t* health = nullptr;
    const CityActor* actor = nullptr;
    CityFightOpponent* opponent = nullptr;
    std::string name;
    bool player = false;
    std::optional<size_t> pedestrian;
};

// OG-485: NPC::Update's body part for `self`, and the Character an Entry names (defined with CityCharacterBodies
// below).
CityCharacterBody* cityNpcBodyUpdate(CityPlayback& playback, const MeleeBody& self);
CityCharacterBody* cityCharacterBodyOf(CityPlayback& playback, const MeleeBody& self);
std::optional<MeleeBody> cityCharacterMeleeBody(const CityCharacterBodies& bodies, const CityCharacterBodies::Entry& e);
// OG-489: NPC::setHitByCar(true) 0x2fef75 and NPC::SetTarget 0x3009d1 of a SpawnPoint pedestrian (defined with the
// pedestrians below).
void cityNpcSetHitByCar(CityPlayback& p, CityMeleeState& melee);
// OG-487: NPC::SetTarget 0x3009d1 over any CityRender NPC's words (a pedestrian's or a fight NPC's), `metatype` its
// LevelObject::GetMetatype (NPC::isCop).
void cityNpcSetTarget(CityPlayback& p, CityMeleeState& melee, std::int32_t metatype, const RetailVehicle* car,
                      const std::optional<std::string>& character);
CityPedestrianNpc& cityPedestrianOf(CityPlayback& p, const MeleeBody& body);
// OG-487: NPC::Update 0x2ffe0d's down part with health (defined with the pedestrians below).
void cityNpcDownUpdate(MeleeBody self, CityCharacterBody* body, const std::array<float, 3>& position, int32_t elapsed,
                       int32_t maxHealth, const std::function<void(std::int32_t, RetailVehicle&)>& applyDamage);
// OG-537: Character::exitVehicle 0x2f6001 of a SpawnPoint crew pedestrian (defined with the pedestrians below).
class MeleeNpc;
void cityPedestrianExitVehicle(MeleeNpc& n, bool left);
// OG-686: Character::hijacked 0x2f64b9 of a car's thrown out driver.
void cityPedestrianHijacked(MeleeNpc& n);
// OG-595: an NPC's way to a car door and its pull-out of the driver (defined with the crew's car transitions below).
void cityNpcGoToVehicle(MeleeNpc& n, const std::shared_ptr<CityVehiclePhysics>& car, bool left, bool run, bool force,
                        bool flag);
void cityNpcReapproachVehicle(MeleeNpc& n);
bool cityNpcArriveAtVehicle(MeleeNpc& n);
void cityNpcThrowOutDriver(MeleeNpc& n, bool left);
void cityNpcBeforeUpdate(MeleeNpc& n);
CityCharacterBodies::Entry* cityNpcEntry(CityPlayback& playback, const MeleeBody& self);
bool cityNpcRides(CityPlayback& playback, const std::string& name);

// OG-487: a car as a melee LevelObject identity (the Vehicle itself: a RetailLevelObject, as the AIManager passes it).
MeleeObject meleeVehicleToken(const RetailVehicle* car)
{
    return car ? static_cast<MeleeObject>(const_cast<RetailVehicle*>(car)) : nullptr;
}

// OG-489: the SpawnPoint pedestrian of a body entry as the melee code reaches it (nullopt: its slot is empty).
std::optional<MeleeBody> cityPedestrianMeleeBody(const CityPlayback& p, const CityCharacterBodies::Entry& e)
{
    if (!e.pedestrian || !p.pedestrian) return std::nullopt;
    const auto slot = p.pedestrian(*e.pedestrian);
    if (!slot.pose || !slot.npc || !slot.npc->actor) return std::nullopt;
    return MeleeBody{&slot.npc->melee, slot.pose, &slot.npc->health, slot.npc->actor, nullptr, e.name, false, e.pedestrian};
}

const CityActor* meleeActorNamed(const CityOpening& opening, std::string_view name)
{
    for (const auto& actor : opening.actors)
        if (actor.payphoneOnly && actor.name == name) return &actor;
    return nullptr;
}

MeleeObject meleeToken(const CityMeleeState& melee)
{
    return reinterpret_cast<MeleeObject>(const_cast<CityMeleeState*>(&melee));
}

// OG-457: LevelObject::s_type[getObjectType()] of a melee body, one fact for its own Character (combatCategory),
// another Character's view of it (objectCategory: Character::punch's target filter 0x2f71c6, PlayerTest::attack's
// kick test) and Character::punched's victim test: the Player is category 8, a fight NPC category 5.
int32_t meleeCategory(const MeleeBody& body)
{
    return body.player ? 8 : 5;
}

// Character::setAnimation 0x2f1d91 on a body's clock: the original guards and commit, with the clip interval of the
// requested animation (its anim_ingame clip; the original reads the shared timeline's interval).
bool meleeSetAnimation(MeleeBody& body, int32_t id, float speed, bool loop, bool rootMotion, bool directional)
{
    auto& melee = *body.melee;
    int32_t start = 0, end = 0;
    if (id != -1) {
        const auto clip = body.actor->combatClips.find(id);
        if (clip == body.actor->combatClips.end() || !clip->second.source)
            throw std::logic_error("CityPlayback melee AI: " + body.name + " has no clip for Character animation " +
                                   std::to_string(id) + ".");
        start = clip->second.source->startMs;
        end = clip->second.source->endMs;
    }
    const auto result = selectRetailAnimation(melee.clock, {id, speed, loop, rootMotion, directional}, start, end,
                                              melee.movementFlags, false, 0);
    if (melee.clock.animation != -1) melee.lastAnimation = melee.clock.animation;
    return result.selection == RetailAnimationSelection::accepted;
}

// OG-622: PlayerTest::setAnim 0x3018d1 on CityRender's player: Character::setAnimation and, when it accepts, the root
// cache's X / Y (Character +0x44 / +0x48) = the Bip01-node's getPosition (0x3018fa..0x301908): (0, 0) after
// updateAnimation's setPosition(0, 0, 0), so a clip chosen here measures its root from its own origin and not from the
// previous clip's last sample (a plain setAnimation, vt+0xa0, leaves the cache). Z stays. Without a root (+168 NULL, or no
// updateAnimation yet: the clock has no sample to replace) the cache stays.
void cityPlayerSetAnim(MeleeBody& player, int32_t id, bool loop, bool rootMotion, bool directional, float speed)
{
    // OG-643: the one body, the retail session's Player's too (retail_player.h).
    auto& melee = *player.melee;
    retailPlayerSetAnim(
        id, loop, rootMotion, directional, speed,
        [&](int32_t clip, float rate, bool loops, bool root, bool stored) {
            return meleeSetAnimation(player, clip, rate, loops, root, stored);
        },
        [&]() -> std::optional<std::array<float, 3>> {
            if (!melee.rootPosition) return std::nullopt;
            return *melee.rootPosition;
        },
        melee.clock.cachedRoot);
}

// The Fists weapon (WeaponManager::createWeapon(0), metatype 50): the scalar reads the melee code makes.
class MeleeFists final : public RetailCombatWeapon {
public:
    explicit MeleeFists(const CityPayphoneRoute& route) : route(route) {}
    std::int32_t weaponType() override { return 0; }
    std::int32_t clip() override { meleeUnported("Weapon::getClip 0x330361 on Fists"); }
    std::int32_t range() override { return static_cast<std::int32_t>(route.handRangeCm); }
    std::int32_t cone() override { return route.handConeDegrees; }
    std::int32_t damage() override { return route.handDamage; }
    bool isDouble() override { return false; }
    bool isReady(bool) override { meleeUnported("Weapon::isReady 0x330a49 on Fists"); }
    RetailCombatPoint position() override { meleeUnported("Weapon position on Fists"); }
    void shoot(bool, const RetailCombatPoint&, RetailCombatPoint&) override { meleeUnported("Weapon::shoot 0x331021"); }
    void shootProjectile(const RetailCombatPoint&) override { meleeUnported("Weapon::shootProjectile 0x330fc5"); }
    void reloadRocket() override { meleeUnported("Weapon::reloadRocket 0x330581"); }
    void* sceneNode() override { return nullptr; } // Fists has no model (equipWeapon attaches none)
    void* secondaryNode() override { return nullptr; }
    // OG-489: LevelObject +4 as LevelObject::Load 0x316fed left it: the Fists record's objectFields[0] (metatypes.gmap 50:
    // 0x3, no Weapon::dropsOnNPCDeath bit 8).
    std::uint32_t flags4() override
    {
        const auto found = route.weaponMetatypes.find(50);
        if (found == route.weaponMetatypes.end()) throw std::runtime_error("Missing retail weapon metatype 50");
        return static_cast<std::uint32_t>(found->second.object.objectFields[0]);
    }
    std::int32_t metatype() override { return 50; }

private:
    const CityPayphoneRoute& route;
};

// OG-614: whether the player's skeleton of a clip on its Character clock is the one Character::updateAnimation 0x2f3489
// left (a first evaluation ran; not with OPENGANGSTAR_OG614_LEGACY_ROOT_MOTION=1).
bool cityPlayerClockRoot(const CityMeleeState& melee)
{
    return !cityOg614LegacyRootMotion() && melee.rootPosition.has_value();
}

// OG-614: that skeleton: the clip at the clock's time with the Bip01-node at its setPosition (0x2f367a..0x2f368a: the
// root's translation never reaches the draw, the body moved by it), and `world` (the scene node's placement on the
// ground) raised by +156, as PlayerTest::Update's setPosition(X, Y, shadowBaseHeight + +156) (0x3053bc..0x3053e2).
std::vector<Transform> cityPlayerClockSkeleton(const CityActor& actor, const CityMeleeState& melee,
                                               const CityAnimationClip& clip, double time, Transform& world)
{
    world[3][2] += melee.rootHeight156;
    return animatedSkeleton(actor.model, clip, time, false, &*melee.rootPosition);
}

// OG-422: the skeleton a melee body shows (CityRender's clip for it: the melee clock's, held while down, else the
// rest pose; the player's clock carries only its punched reactions) and its world placement (actorTransform).
struct MeleePose {
    std::vector<Transform> joints;
    Transform world;
};
MeleePose meleeBodyPose(const MeleeBody& body)
{
    const auto& actor = *body.actor;
    MeleePose pose;
    pose.world = actorTransform(actor, body.pose);
    const auto [clip, time] = cityMeleeClip(actor, *body.melee);
    // OG-614: the player's clip is its Character clock's, evaluated by Character::updateAnimation 0x2f3489: the root at
    // its setPosition and the scene node raised by +156 (cityPlayerClockSkeleton).
    if (body.player && clip && cityPlayerClockRoot(*body.melee)) {
        pose.joints = cityPlayerClockSkeleton(actor, *body.melee, *clip, time, pose.world);
        return pose;
    }
    // OG-696: an NPC's likewise (cityNpcClipSkeleton). The player's before the first evaluation keeps the clip's root.
    pose.joints = !clip       ? restSkeleton(actor.model)
                  : body.player ? animatedSkeleton(actor.model, *clip, time, clip->name == "move_walk")
                                : cityNpcClipSkeleton(actor.model, *clip, time);
    return pose;
}

// OG-668: Character +156 (0x2f3670..0x2f3678: the Bip01-node's own Z after the clip's evaluation) of the clip a melee body
// shows, or of its rest pose. LevelObject::GetPosition 0x31684d is the scene node's absolute position, which NPC::Update
// (0x3001e8's SetPosition) and PlayerTest::Update (0x3053bc..0x3053e2) keep this high above the ground.
float meleeRootHeight156(const MeleeBody& body)
{
    if (body.player && body.melee->clock.animation != -1 && cityPlayerClockRoot(*body.melee)) return body.melee->rootHeight156;
    const auto [clip, time] = cityMeleeClip(*body.actor, *body.melee);
    return cityClipRootHeight(body.actor->model, clip, time).value_or(0.f); // no scene: unit fixtures only (updatePlayerReaction)
}

std::optional<size_t> meleeNodeIndex(const CityActor& actor, std::string_view name)
{
    const auto& nodes = actor.model.nodes;
    const auto node = std::find_if(nodes.begin(), nodes.end(), [&](const CityNode& entry) { return entry.name == name; });
    if (node == nodes.end()) return std::nullopt;
    return static_cast<size_t>(node - nodes.begin());
}

// The absolute transformation of a body's scene node (the hand weapon nodes NPC +324 / +328 the gun hangs from).
Transform meleeNodeWorld(const MeleeBody& body, std::string_view name)
{
    const auto index = meleeNodeIndex(*body.actor, name);
    if (!index) throw std::logic_error("CityPlayback melee AI: " + body.name + " has no " + std::string(name) + ".");
    const auto pose = meleeBodyPose(body);
    return compose(pose.world, pose.joints.at(*index));
}

// Character::getSkinMesh's (+172) transformed bounding box: CColladaSkinnedMesh's joint-box computation over the live
// joint absolutes (computeRetailSkinBounds) of the skeleton CityRender draws the body with. OG-447: also the box
// LevelObject::isVisibleOnScreen 0x31696d tests against the camera's SViewFrustum.
RetailBatchBox meleeSkinBox(const MeleeBody& body)
{
    const auto& actor = *body.actor;
    if (actor.skins.empty()) throw std::logic_error("CityPlayback melee AI: " + body.name + " has no skinned mesh.");
    const auto& skin = actor.skins.front();
    const auto pose = meleeBodyPose(body);
    std::vector<RetailSkinBoundsMatrix> matrices;
    matrices.reserve(skin.joints.size());
    for (const auto& joint : skin.joints) matrices.push_back(sceneMatrix(compose(pose.world, pose.joints.at(joint.node))));
    std::vector<RetailSkinBoundsJoint> live;
    live.reserve(matrices.size());
    for (const auto& matrix : matrices) live.push_back({&matrix, false});
    const auto box = computeRetailSkinBounds(live, skin.jointBoundsCm);
    return {box[0], box[1]};
}

// OG-422: PhysicsBodyData +4's transformedBoundingBox Z of a Character body (meleeSkinBox), the box CastRay 0x3179d5
// tests the hit height against.
RetailPhysicsZBounds meleeBodyBounds(const MeleeBody& body)
{
    const auto box = meleeSkinBox(body);
    return {box.minimum[2], box.maximum[2]};
}

// OG-422: an armed NPC's Weapon (WeaponManager::createWeapon(type) 0x33172d, Weapon::Load 0x330665) over its
// CityMeleeState::Weapon words. Every Weapon function runs the ported Weapon.cpp (RetailWeaponState) on a state
// loaded from the retail metatype and restored from those words (clip, +0x58 flags, +0x5c last shot), which it
// writes back. The gun scene hangs from the right hand's r_h_weapon-node (NPC::equipWeapon 0x2fe269, the second gun
// of a double weapon from l_h_weapon-node); its LevelObject::GetPosition is that node's absolute position, and the
// muzzle flash's parent is the gun's flash_dummy_gun-node, whose absolute position starts Weapon::shoot's bullet
// trace. CityRender draws the flash and the gun (OG-431, city_combat_draw.h); drawMuzzleFlash records the flash origin.
// OG-496: the Player's Weapon is its WeaponManager's current one (PlayerTest::getWeapon 0x301745 /
// WeaponManager::getCurrentWeapon 0x3314b9, CityPlayback::playerArmory) when that is a gun: every Weapon function runs
// on that persistent RetailWeaponState (its clip and last shot are the WeaponManager's), with this object as the
// Weapon.cpp callees for the call (CityPlayerArmory::bindWeaponScene) and the same muzzle identities as an NPC gun.
class MeleeGun final : public RetailCombatWeapon,
                       private RetailWeaponSelf,
                       private RetailWeaponHost,
                       private RetailWeaponObjects {
public:
    MeleeGun(CityPlayback& playback, const CityPayphoneRoute& route, const MeleeBody& owner)
        : playback(playback), route(route), owner(owner)
    {
    }

    // WeaponManager::createWeapon(type) then Weapon::Load: a new Weapon (clip = clipSize, last shot 0).
    void create(int32_t type)
    {
        if (type < 0 || type >= int32_t(retailWeaponTypeMetatypes.size()))
            throw RetailWeaponError("WeaponManager::createWeapon 0x33172d: weapon type " + std::to_string(type) +
                                    " outside its 10-entry metatype list.");
        auto& words = owner.melee->weapon;
        words = {};
        words.type = type;
        words.metatype = static_cast<uint32_t>(retailWeaponTypeMetatypes[size_t(type)]); // retail_weapon_manager.h
        if (type == 0) return; // Fists (MeleeFists)
        RetailWeaponState state(*this, *this, *this);
        state.loadScalars(definition());
        words.clip = state.clip();
        words.flags = state.flags();
        words.lastShot = state.lastShot();
    }

    // OG-496: the Player's current gun in its WeaponManager (NULL: Fists, or no WeaponManager bound). OG-496 review:
    // a gun whose clips CityRender's player does not carry (cityPlayerGunCarried) is NULL too: the Player attacks,
    // locks and is drawn with Fists, as before OG-496 (counted, open item), so it is never left without an attack.
    RetailWeaponState* playerWeapon() const
    {
        if (!owner.player || !playback.playerArmory) return nullptr;
        auto* manager = playback.playerArmory->weaponManager();
        auto* current = manager ? manager->getCurrentWeapon() : nullptr;
        return current && current->weaponType() != 0 && cityPlayerGunCarried(*owner.actor, *current) ? current : nullptr;
    }
    uint32_t weaponMetatype() const
    {
        if (auto* weapon = playerWeapon()) return playback.playerArmory->weaponMetatype(*weapon);
        return owner.melee->weapon.metatype;
    }

    const CityWeaponMetatype& definition() const
    {
        const auto metatype = weaponMetatype();
        const auto found = route.weaponMetatypes.find(metatype);
        if (found == route.weaponMetatypes.end())
            throw std::runtime_error("Missing retail weapon metatype " + std::to_string(metatype));
        return found->second;
    }

    std::int32_t weaponType() override
    {
        if (auto* weapon = playerWeapon()) return weapon->weaponType();
        return owner.melee->weapon.type;
    }
    std::int32_t clip() override
    {
        if (auto* weapon = playerWeapon()) return weapon->clip();
        return owner.melee->weapon.clip;
    }
    std::int32_t range() override { return definition().range; }
    std::int32_t cone() override { return definition().cone; }
    std::int32_t damage() override { return definition().damage; }
    bool isDouble() override { return definition().doubleWeapon; }
    bool isReady(bool ignoreClip) override
    {
        return run([&](RetailWeaponState& state) { return state.isReady(ignoreClip); });
    }
    RetailCombatPoint position() override { return meleeNodeWorld(owner, "r_h_weapon-node")[3]; }
    void shoot(bool flag, const RetailCombatPoint& target, RetailCombatPoint& normal) override
    {
        run([&](RetailWeaponState& state) {
            state.shoot(flag, target, normal);
            return true;
        });
    }
    void shootProjectile(const RetailCombatPoint&) override { meleeUnported("Weapon::shootProjectile 0x330fc5"); }
    void reloadRocket() override { meleeUnported("Weapon::reloadRocket 0x330581"); }
    void* sceneNode() override { return &mainGun; }
    void* secondaryNode() override { return isDouble() ? &secondGun : nullptr; }
    // OG-489: LevelObject +4 as Weapon::Load's LevelObject::Load left it: the record's objectFields[0] (Beretta 8: 0xb,
    // Weapon::dropsOnNPCDeath's bit 8 set).
    std::uint32_t flags4() override { return static_cast<std::uint32_t>(definition().object.objectFields[0]); }
    std::int32_t metatype() override { return static_cast<std::int32_t>(weaponMetatype()); }

    // OG-496: Character::checkForWeaponReload 0x2f207d's Weapon::reload(unlimited, ammo) 0x330bf9 on the Player's gun,
    // with its playReloadSound reaching this object's SoundManager queue.
    template <class F> void withPlayerWeapon(F&& body)
    {
        auto* weapon = playerWeapon();
        if (!weapon) throw std::logic_error("OG-496: the Player's gun read with Fists current.");
        run([&](RetailWeaponState& state) {
            body(state);
            return true;
        });
    }

    // OG-447: the Weapon object of these words (Fists included: metatype 50) as Weapon::Load leaves it, for the reads
    // PlayerTest::getAttackableTarget 0x303315 makes (getWeaponType 0x303330, getRange 0x3033c0).
    template <class F> auto withLoaded(F&& body)
    {
        RetailWeaponState state(*this, *this, *this);
        state.loadScalars(definition());
        return body(state);
    }

private:
    template <class F> bool run(F&& body)
    {
        if (auto* weapon = playerWeapon()) {
            // OG-496: the persistent Weapon of the Player's WeaponManager, with this object's callees and muzzle
            // identities for the call (Weapon::loadWeaponFlash's nodes are CityPlayback's, as for an NPC gun).
            struct Binding {
                CityPlayerArmory& armory;
                RetailWeaponState& state;
                RetailWeaponState::Nodes saved;
                Binding(CityPlayerArmory& a, RetailWeaponState& s, RetailWeaponHost* host)
                    : armory(a), state(s), saved(s.nodes())
                {
                    armory.bindWeaponScene(host);
                }
                ~Binding()
                {
                    state.nodes() = saved;
                    armory.bindWeaponScene(nullptr);
                }
            } binding(*playback.playerArmory, *weapon, this);
            setMuzzleNodes(*weapon);
            return body(*weapon);
        }
        auto& words = owner.melee->weapon;
        RetailWeaponState state(*this, *this, *this);
        state.loadScalars(definition());
        state.setClip(words.clip);
        state.setFlags(words.flags);
        state.setLastShot(words.lastShot);
        setMuzzleNodes(state);
        const bool result = body(state);
        words.clip = state.clip();
        words.flags = state.flags();
        words.lastShot = state.lastShot();
        return result;
    }

    void setMuzzleNodes(RetailWeaponState& state)
    {
        const auto model = route.weaponModels.find(weaponMetatype());
        const bool timeline = model != route.weaponModels.end() && model->second.muzzleTimeline;
        if (!definition().muzzle.empty()) {
            // Weapon::loadWeaponFlash 0x3305c9: the flash scene and its first animator's timeline.
            state.nodes().muzzle = &mainMuzzle;
            if (timeline) state.nodes().timeline = &mainMuzzle;
            if (isDouble()) {
                state.nodes().second = &secondGun;
                state.nodes().secondMuzzle = &secondMuzzle;
                if (timeline) state.nodes().secondTimeline = &secondMuzzle;
            }
        }
    }

    // ---- RetailWeaponSelf (sceneNode and flags4 are RetailCombatWeapon's above: the same LevelObject words)
    RetailLevelObject* levelObject() override { return nullptr; }

    // ---- RetailWeaponHost
    std::uint32_t realTime() override { return playback.meleeRealTimeMs; }
    void playSound(std::int32_t id) override { playback.meleeSounds.push_back(id); }
    void recordWeapon(std::int32_t, bool) override { meleeUnported("AchievementManager::recordWeapon (an NPC gun)"); }
    void toggleWeaponSelector(bool) override { meleeUnported("CHudManager::toggleWeaponSelector (an NPC gun)"); }
    void launchRocket(RetailLevelObject*, const RetailWeaponPoint&) override { meleeUnported("Rocket::launch"); }
    void playBulletTrace(const RetailWeaponPoint& start, const RetailWeaponPoint& target, bool flag,
                         const RetailWeaponPoint& impact) override
    {
        if (!playback.bulletTraces) playback.bulletTraces = std::make_shared<CityBulletTraces>();
        playback.bulletTraces->random = playback.random48;
        playback.bulletTraces->view = playback.bulletTraceView; // OG-431
        playback.bulletTraces->manager.playBulletTrace(start, target, flag, impact);
        if (!owner.player) ++playback.npcShots; // OG-496: the Player's are CityPlayback::playerShots
    }
    RetailWeaponPoint muzzleOrigin(RetailWeaponNode muzzle) override
    {
        // muzzle->getParent()->getAbsolutePosition(): the gun's flash_dummy_gun-node under its hand node.
        const auto model = route.weaponModels.find(weaponMetatype());
        if (model == route.weaponModels.end() || !model->second.flashDummy)
            throw std::logic_error("Weapon::loadWeaponFlash: the gun scene has no flash_dummy_gun-node.");
        const auto hand = meleeNodeWorld(owner, muzzle == &secondMuzzle ? "l_h_weapon-node" : "r_h_weapon-node");
        return compose(hand, nodeTransform(*model->second.flashDummy))[3];
    }
    void setPhotoTaken() override { meleeUnported("Weapon::photo (an NPC gun)"); }
    void setVisible(RetailWeaponNode node, bool visible) override
    {
        // Weapon::show / hide on the gun scenes: CityRender draws the gun of every armed body it draws (CityArmedHand).
        if (node != &mainMuzzle && node != &secondMuzzle) return;
        if (visible) playback.muzzleFlash = muzzleOrigin(node);
        // OG-431: the flash node's visibility, which CityRender's flash scene takes (city_combat_draw.h).
        owner.melee->weapon.muzzleShownMs[node == &secondMuzzle ? 1 : 0] =
            visible ? std::optional<uint32_t>(playback.meleeRealTimeMs) : std::nullopt;
        if (visible) owner.melee->weapon.muzzleMetatype = weaponMetatype(); // OG-504
    }
    void addChild(RetailWeaponNode, RetailWeaponNode) override { meleeUnported("ISceneNode::addChild (Weapon)"); }
    void removeAll(RetailWeaponNode) override { meleeUnported("ISceneNode::removeAll (Weapon)"); }
    void remove(RetailWeaponNode) override { meleeUnported("ISceneNode::remove (Weapon)"); }
    void updateAbsolutePosition(RetailWeaponNode, bool) override { meleeUnported("updateAbsolutePosition (Weapon)"); }
    void drop(RetailWeaponNode) override { meleeUnported("IReferenceCounted::drop (Weapon)"); }
    RetailWeaponNode sceneNodeFromUid(RetailWeaponNode, std::string_view) override
    {
        meleeUnported("getSceneNodeFromUID (Weapon)");
    }
    std::optional<RetailWeaponTimeline> firstTimeline(RetailWeaponNode) override
    {
        meleeUnported("getAnimators (Weapon)");
    }
    // drawMuzzleFlash's restart of the flash timeline (WepaonAnimCallback hides the flash at its end).
    void setLoop(RetailWeaponTimeline, bool) override {}
    void jumpToStart(RetailWeaponTimeline) override {}
    void jumpToEnd(RetailWeaponTimeline) override { meleeUnported("ITimelineController::jumpTo end (Weapon)"); }
    void setFlashCallback(RetailWeaponTimeline, RetailWeaponNode) override {}
    RetailWeaponNode constructFlash(const std::string&) override { meleeUnported("constructScene (Weapon flash)"); }
    RetailWeaponNode constructSecondary(const std::string&) override { meleeUnported("constructScene (second gun)"); }
    void setMaterialFlag(RetailWeaponNode, std::uint32_t, bool) override { meleeUnported("SetMaterialFlag (Weapon)"); }
    void addToRoot(RetailWeaponNode) override { meleeUnported("addToRoot (Weapon)"); }

    // ---- RetailWeaponObjects
    RetailWeaponState* createWeapon(std::int32_t) override { meleeUnported("CreateGameObjectFromMetatype (Weapon)"); }
    RetailLevelObject* createRocket() override { meleeUnported("CreateGameObjectFromMetatype(126)"); }
    void addGameObjectOfType(RetailLevelObject*) override { meleeUnported("AddGameObjectOfType (Weapon)"); }
    void destroyWeapon(RetailWeaponState&) override { meleeUnported("~Weapon (WeaponManager::clean)"); }

    CityPlayback& playback;
    const CityPayphoneRoute& route;
    MeleeBody owner;
    // Scene node identities: the gun scenes and their muzzle flashes.
    char mainGun = 0, secondGun = 0, mainMuzzle = 0, secondMuzzle = 0;
};

} // namespace

bool cityPlayerGunCarried(const CityActor& player, const RetailWeaponState& weapon)
{
    if (!weapon.isGun()) return false;
    const auto has = [&](int32_t id) {
        const auto clip = player.combatClips.find(id);
        return clip != player.combatClips.end() && clip->second.source;
    };
    // OG-498: a two-handed weapon's idle and run (getSpecificAnimation 0x2f1a31: 165 -> 166, 188 -> 189), which
    // PlayerTest's own idle and run select with it, and which Character::ready 0x2f26ad tests the idle against.
    if (weapon.isTwoHanded() && (!has(166) || !has(189))) return false;
    // OG-504: the sniper (8) is no Character::shoot gun: PlayerTest::attack 0x305a1d snipes in sniper mode
    // (CControlManager::enterSniping). Its clips are Character::goToCombatIdle 0x2f2581's 64 (enterSniping), the
    // Character::goFromCombatToIdle 0x2f27c9 return from it 71 (exitSniping), Character::ready 0x2f26ad's 145 and
    // setReloadAnimation's 68 (Character::checkForWeaponReload 0x2f207d on foot).
    if (weapon.weaponType() == 8) return has(64) && has(68) && has(71) && has(145);
    std::array<int32_t, 5> clips{};
    switch (weapon.weaponType()) {
    case 1: clips = {140, 50, 53, 51, 54}; break;
    case 5: clips = {140, 50, 52, 51, 54}; break;
    case 2: clips = {142, 59, 62, 60, 63}; break;
    case 6: clips = {142, 59, 61, 60, 63}; break;
    case 3: clips = {146, 73, 78, 76, 80}; break;
    case 4: clips = {146, 73, 77, 75, 80}; break;
    // 7 (Weapon::isProjectile) and 9 (the camera) are no gun.
    default: return false;
    }
    return std::all_of(clips.begin(), clips.end(), has);
}

// OG-498: the clip of PlayerTest's own run (walking) or idle when getSpecificAnimation maps it (a carried two-handed
// gun: 189 / 166, the Player's combatClips); NULL when the request stays 188 / 165 (the unarmed run, the actor's idle).
static const CityAnimationClip* cityPlayerOwnClip(const CityPlayback& playback, const CityActor& player, bool walking)
{
    const int32_t request = walking ? 188 : 165;
    const auto id = cityPlayerSpecificAnimation(playback, player, request);
    if (id == request) return nullptr;
    const auto clip = player.combatClips.find(id);
    if (clip == player.combatClips.end() || !clip->second.source)
        throw std::logic_error("OG-498: the Player has no clip for getSpecificAnimation(" + std::to_string(request) +
                               ") = " + std::to_string(id) + ".");
    return &clip->second;
}

static float cityPlayerRunSpeed(const CityPlayback& playback, const CityOpening& opening)
{
    if (const auto* run = cityPlayerOwnClip(playback, openingPlayer(opening), true)) return meleeRootSpeed(*run);
    return opening.runSpeed;
}

int32_t cityPlayerSpecificAnimation(const CityPlayback& playback, const CityActor& player, int32_t request)
{
    struct Specific final : RetailSpecificAnimationHost {
        const RetailWeaponState* gun = nullptr;
        std::int32_t animationContext() override { return 0; } // PlayerTest's Character +212 (only NPC::Load sets it)
        std::int32_t weaponType() override { return gun ? gun->weaponType() : 0; }
        bool weaponTwoHanded() override { return gun && gun->isTwoHanded(); } // Weapon::isTwoHanded 0x330391
    } host;
    // MeleeGun::playerWeapon's rule: the current gun when the Player carries it, else Fists (type 0, not two-handed).
    auto* manager = playback.playerArmory ? playback.playerArmory->weaponManager() : nullptr;
    if (auto* current = manager ? manager->getCurrentWeapon() : nullptr;
        current && current->weaponType() != 0 && cityPlayerGunCarried(player, *current))
        host.gun = current;
    return retailCharacterSpecificAnimation(request, host);
}

// OG-668
static char bloodSplashRecordNode; // m_bloodSplash of every record: a copied playback keeps a valid identity
static void requireBloodSplashRecord(const void* node, const char* call)
{
    if (node != &bloodSplashRecordNode)
        throw std::logic_error(std::string("OG-668: ") + call + " of a node CityBloodSplashRecord::grab did not return.");
}
void* CityBloodSplashRecord::grab(std::int32_t)
{
    ++grabs;
    return &bloodSplashRecordNode;
}
void CityBloodSplashRecord::setMaterialFlag(void* node, std::uint32_t flag, bool value)
{
    requireBloodSplashRecord(node, "SetMaterialFlag");
    materialFlags[flag] = value;
}
void CityBloodSplashRecord::addToRoot(void* node)
{
    requireBloodSplashRecord(node, "addChild");
    inRoot = true;
}
void CityBloodSplashRecord::setVisible(void* node, bool value)
{
    requireBloodSplashRecord(node, "setVisible");
    visible = value;
}
void CityBloodSplashRecord::setPosition(void* node, const std::array<float, 3>& value)
{
    requireBloodSplashRecord(node, "setPosition");
    position = value;
}
void CityBloodSplashRecord::updateAbsolutePosition(void* node, bool)
{
    requireBloodSplashRecord(node, "updateAbsolutePosition");
    absolutePosition = position; // a child of the root node, which stays at the origin
}
bool CityBloodSplashRecord::restartTimeline(void* node)
{
    requireBloodSplashRecord(node, "getAnimators");
    ++restarts;
    return true;
}

static CityBloodSplash& cityBloodSplash(CityPlayback& playback)
{
    auto* drawn = playback.itemDrops ? playback.itemDrops->bloodSplash() : nullptr;
    if (drawn) return *drawn;
    if (!playback.bloodSplashRecord) playback.bloodSplashRecord = std::make_shared<CityBloodSplashRecord>();
    return *playback.bloodSplashRecord;
}

namespace {
class MeleeNpc final : public RetailNpcCombat, public RetailNpcCombatHost, public RetailAiNpcCore {
public:
    MeleeNpc(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain, MeleeBody self)
        : playback(playback), opening(opening), terrain(terrain), self(std::move(self)), fists(*opening.payphone),
          gun(playback, *opening.payphone, this->self), splash(cityBloodSplash(playback))
    {
        // Character::s_fistsCombatSequence as the first Character::bindAnimation 0x2f23fd stores it (the player's
        // world-load bind; retail_actor_animation.cpp retainAnimatorTimeline).
        splash.globals.fistsCombatSequence = {144, 94, 92, 93, 95, 90, 91};
    }

    RetailNpcCombatContext context() { return {*this, *this, characterGlobals, splash.globals}; }
    // OG-422: NPC +388, the equipped Weapon: Fists (type 0) or the gun createWeapon built. OG-496: the Player's is its
    // WeaponManager's current Weapon (PlayerTest::getWeapon 0x301745): a gun whose clips CityRender's player carries
    // (cityPlayerGunCarried), else Fists (a gun without them: CityPlayback::playerUnboundGunAttacks, open item).
    RetailCombatWeapon& weapon()
    {
        if (self.player) return playerGunCarried() ? static_cast<RetailCombatWeapon&>(gun) : fists;
        if (self.melee->weapon.type == 0) return fists;
        return gun;
    }
    // OG-496: the Player's current gun, when CityRender's player carries every clip Character.cpp selects for its
    // weapon type (Character::ready 0x2f26ad, goToCombatIdle 0x2f257d, shoot 0x2f55d1, setReloadAnimation,
    // goFromCombatToIdle 0x2f27c9); OG-498: a two-handed gun also needs getSpecificAnimation's 166 / 189.
    RetailWeaponState* playerGun() { return gun.playerWeapon(); }
    bool playerGunCarried() { return playerGun() != nullptr; }

    // ---- bodies
    std::optional<MeleeBody> body(MeleeObject object)
    {
        if (!object) return std::nullopt;
        if (object == meleeToken(playback.playerCombat)) {
            if (!playback.player) return std::nullopt;
            return MeleeBody{&playback.playerCombat, &*playback.player, &playback.playerHealth, &openingPlayer(opening),
                             nullptr, "Player", true};
        }
        for (auto& [name, opponent] : playback.locoOpponents)
            if (object == meleeToken(opponent.melee))
                return MeleeBody{&opponent.melee, &opponent.pose, &opponent.health, meleeActorNamed(opening, name),
                                 &opponent, name, false};
        if (object == meleeToken(playback.payphoneMelee) && playback.payphonePursuer && playback.payphoneAttack)
            return MeleeBody{&playback.payphoneMelee, &*playback.payphonePursuer, &playback.payphoneOpponentHealth,
                             meleeActorNamed(opening, playback.payphoneAttack->attacker), nullptr,
                             playback.payphoneAttack->attacker, false};
        // OG-489: a SpawnPoint pedestrian with a body entry (a shot's CastRay hit, its own NPC::Update).
        if (auto* bodies = playback.characterBodies.get())
            for (auto& [slot, e] : bodies->pedestrians)
                if (auto b = cityPedestrianMeleeBody(playback, *e); b && object == meleeToken(*b->melee)) return b;
        if (carObject(object) || isPlayerVehicle(object))
            throw std::logic_error("OG-487: a Character read of a car (a category-3 Vehicle: a car target, a CastRay hit).");
        throw std::logic_error("CityPlayback melee AI: unknown LevelObject identity.");
    }
    // OG-487: the NPC words whose Character +260 names the car `object` is (CityMeleeState::vehicleTarget; a car token
    // circulates only from such a store). NULL: `object` is no car target.
    const CityMeleeState* vehicleHolder(MeleeObject object)
    {
        if (!object) return nullptr;
        const auto holds = [&](const CityMeleeState& m) { return m.vehicleTarget && meleeVehicleToken(m.vehicleTarget) == object; };
        if (holds(*self.melee)) return self.melee;
        if (holds(playback.payphoneMelee)) return &playback.payphoneMelee;
        for (auto& [name, opponent] : playback.locoOpponents)
            if (holds(opponent.melee)) return &opponent.melee;
        if (auto* bodies = playback.characterBodies.get())
            for (auto& [slot, e] : bodies->pedestrians)
                if (auto b = cityPedestrianMeleeBody(playback, *e); b && holds(*b->melee)) return b->melee;
        return nullptr;
    }
    // OG-487: a car as MeleeNpc meets it: the Vehicle of the terrain's vehicle world that `object` is (`live`: a
    // CastRay hit's owner, a car target still there; only addresses are compared, so a car that left the world is never
    // read) and the NPC words whose +260 names it (`holder`: a car target, which keeps its words after the car left the
    // world: the original's despawned pooled Vehicle). nullopt: `object` is no car.
    struct CarObject {
        RetailVehicle* live = nullptr;
        const CityMeleeState* holder = nullptr;
    };
    std::optional<CarObject> carObject(MeleeObject object)
    {
        if (!object) return std::nullopt;
        CarObject car;
        car.holder = vehicleHolder(object);
        if (terrain.heightmap) car.live = terrain.heightmap->vehicleWorld().vehicleOf(object);
        if (!car.live && !car.holder) return std::nullopt;
        return car;
    }
    // OG-487: the CityPlayback car as PlayerTest::getVehicle's identity (playerVehicle: the occupied car), which a
    // CastRay hit on the player's car names (Character::shoot compares the hit with it).
    bool isPlayerVehicle(MeleeObject object) { return object && object == playerVehicle(); }
    // OG-487: LevelObject::GetMetatype 0x316a51 of this NPC (NPC::isCop 0x2fd635 in NPC::SetTarget and recordDeath).
    std::int32_t npcMetatype()
    {
        if (self.pedestrian) return cityPedestrianOf(playback, self).metatype;
        if (self.player) throw std::logic_error("OG-487: NPC::isCop of the Player.");
        return self.actor->npcMetatype;
    }
    // OG-487: NPC::SetTarget 0x3009d1 (vt+0xdc) with a car (`car`, its Vehicle maximum health for a car that later
    // leaves the world) or a Character (`character`), or nothing.
    void npcSetTargetTo(const RetailVehicle* car, std::int32_t carMaxHealth, const std::optional<std::string>& character)
    {
        cityNpcSetTarget(playback, *self.melee, npcMetatype(), car, character);
        self.melee->vehicleTargetMaxHealth = car ? carMaxHealth : 0;
    }
    // OG-487: NPC::SetTarget of the car ContactListener::Add's characterVehicle and Character::hitByCar's
    // NPC::notifyAttacked pass. The player's held car (PlayerTest::getVehicle) is the player's token to MeleeNpc, as
    // CityFightAi::toMelee maps the AIManager's player vehicle (MeleeNpc::objectVehicle: the car stands for its seat).
    void npcSetTargetCar(RetailVehicle& car)
    {
        if (&car == cityPlayerHeldVehicle(playback)) npcSetTargetTo(nullptr, 0, std::string("Player"));
        else npcSetTargetTo(&car, car.getMaxHealth(), std::nullopt);
    }
    MeleeBody need(MeleeObject object)
    {
        auto found = body(object);
        if (!found || !found->actor) throw std::logic_error("CityPlayback melee AI: a LevelObject without a Character.");
        return *found;
    }
    MeleeObject tokenOf(const std::optional<std::string>& name)
    {
        if (!name) return nullptr;
        if (*name == "Player") return playback.player ? meleeToken(playback.playerCombat) : nullptr;
        if (const auto opponent = playback.locoOpponents.find(*name); opponent != playback.locoOpponents.end())
            return opponent->second.disabled ? nullptr : meleeToken(opponent->second.melee);
        if (playback.payphoneAttack && playback.payphoneAttack->attacker == *name && playback.payphonePursuer)
            return meleeToken(playback.payphoneMelee);
        if (auto* bodies = playback.characterBodies.get()) // OG-489: a SpawnPoint pedestrian
            for (auto& [slot, e] : bodies->pedestrians)
                if (e->name == *name)
                    if (auto b = cityPedestrianMeleeBody(playback, *e)) return meleeToken(*b->melee);
        return nullptr;
    }
    const CityNpcRecord& record()
    {
        if (!self.actor->npcRecord) throw std::logic_error("CityPlayback melee AI: " + self.name + " has no NPC record.");
        return *self.actor->npcRecord;
    }
    int32_t objectAnimationOf(const MeleeBody& b)
    {
        // The player's clock carries only its punched reactions: -1 there is PlayerTest's other animations (an
        // ended reaction's -1 selects 164 in the same switch, RetailPlayerObject), reported as 165. OG-498: as the idle
        // PlayerTest selects, getSpecificAnimation(165): 166 with a carried two-handed gun.
        if (b.player && b.melee->clock.animation == -1) return cityPlayerSpecificAnimation(playback, *b.actor, 165);
        return b.melee->clock.animation;
    }

    // ---- RetailCharacterCombat (self)
    std::uint32_t& combatFlags240() override { return self.melee->movementFlags; }
    // OG-453: the player's Character +124 (its clock's -1 is PlayerTest's own animations, the idle 165).
    std::int32_t combatAnimation() override { return objectAnimationOf(self); }
    std::int32_t& combatNextAnimation() override { return self.melee->clock.nextAnimation; }
    std::int32_t& combatPunchIndex() override { return self.melee->punchIndex; }
    std::int32_t& combatPunchLast() override { return self.melee->punchLast; }
    std::int32_t& combatKickIndex() override { return self.melee->kickIndex; }
    std::int32_t& combatAccuracy() override { return self.melee->accuracy; }
    float combatHeight156() override { return meleeRootHeight156(self); }
    MeleeObject combatSelf() override { return meleeToken(*self.melee); }
    MeleeObject combatTarget() override // Character +260 (OG-487: a car target's token)
    {
        if (self.melee->vehicleTarget) return meleeVehicleToken(self.melee->vehicleTarget);
        return tokenOf(self.melee->target);
    }
    std::int32_t combatCategory() override { return meleeCategory(self); }
    std::int32_t combatCategory428() override { return record().fields[0]; }
    std::int32_t combatFaction() override
    {
        if (self.opponent && self.opponent->faction) return *self.opponent->faction;
        return record().fields[4];
    }
    std::uint32_t combatFlags356() override { return self.melee->flags356; }
    bool combatSetAnimation(std::int32_t id, float speed, bool loop, bool root, bool directional) override
    {
        // OG-453: the player's 165 (Character::goToIdle) is PlayerTest's own idle, which its clock shows as -1, under
        // Character::setAnimation 0x2f1d91's guards for 165 (a punched reaction it may not interrupt defers it).
        // OG-498: likewise the two-handed idle 166 getSpecificAnimation(165) gives a carried two-handed gun (the
        // switchCombatAnimation returns 80 / 164 / 96, goToIdle): PlayerTest's own idle, drawn from its 166 clip.
        // OG-622: with playerMoveOnClock the idle is on the clock like any other animation.
        if (self.player && !playback.playerMoveOnClock && (id == 165 || id == combatSpecificAnimation(165))) {
            auto& melee = *self.melee;
            if (guardRetailAnimationSelection(melee.clock, {id, speed, loop, root, directional}, melee.movementFlags,
                                              false) != RetailAnimationSelection::accepted)
                return false;
            meleeSetAnimation(self, -1, speed, loop, root, directional);
            return true;
        }
        return meleeSetAnimation(self, id, speed, loop, root, directional);
    }
    // OG-422: Character::shoot 0x2f55d1 (retailCharacterShoot), the armed NPC's shot.
    bool combatShoot(float speed, bool pressed) override
    {
        return retailCharacterShoot(context().characterContext(), speed, pressed);
    }
    RetailCombatWeapon* combatWeaponOrNull() override { return &weapon(); }
    // LevelObject::GetPosition 0x31684d: the scene node, +156 above the ground the pose stands on.
    RetailCombatPoint combatPosition() override { return nodePosition(playback, self); }
    static RetailCombatPoint nodePosition(CityPlayback& playback, const MeleeBody& body)
    {
        // NPC::GetPosition 0x2fd70c: seated (+236 0x400) and hidden (+4 bit 1 clear), the position of the car +188.
        if (body.pedestrian && (body.melee->movementFlags & 0x400u)) {
            const auto& npc = cityPedestrianOf(playback, body);
            if (npc.hidden && npc.inVehicle)
                if (const auto car = npc.vehicle.lock()) return car->vehicle().getPosition();
        }
        auto position = body.pose->position;
        position[2] += meleeRootHeight156(body);
        return position;
    }
    RetailCombatPoint combatFront() override { return meleeFront(meleeRotation(self.pose->yaw)); }
    RetailCombatPoint combatRight() override { return meleeRight(meleeRotation(self.pose->yaw)); }
    RetailActorHeadingQuaternion combatRotation() override { return meleeRotation(self.pose->yaw); }
    void combatSetRotation(const RetailActorHeadingQuaternion& rotation) override { self.pose->yaw = meleeYaw(rotation); }
    std::int32_t combatSpecificAnimation(std::int32_t request) override
    {
        struct Specific final : RetailSpecificAnimationHost {
            MeleeNpc& npc;
            std::int32_t context;
            Specific(MeleeNpc& n, std::int32_t c) : npc(n), context(c) {}
            std::int32_t animationContext() override { return context; }
            std::int32_t weaponType() override { return npc.weapon().weaponType(); }
            bool weaponTwoHanded() override // Weapon::isTwoHanded 0x330391 (Fists: false)
            {
                return npc.weapon().weaponType() != 0 && npc.gun.definition().twoHanded;
            }
        } host{*this, self.player ? 0 : record().fields[1]}; // the player's Character +212 is 0 (only NPC::Load sets it)
        return retailCharacterSpecificAnimation(request, host);
    }
    bool combatIsPlayer() override { return self.player; } // Character::isPlayer 0x2f1999
    bool combatIsDead() override { return *self.health <= 0; }
    void combatGoToIdle() override // Character::goToIdle 0x2f1cfd
    {
        const auto idle = combatSpecificAnimation(165);
        if (self.melee->clock.animation != idle) combatSetAnimation(idle, 1.f, true, false, false);
    }
    void combatRunToLocation(const RetailCombatPoint& point) override // NPC::runToLocation 0x2fd789
    {
        if (combatIsDead()) return;
        self.melee->flags356 = (self.melee->flags356 & 0xffffbfe2u) | 2;
        npcSetDestination(point, 100);
        npcCharacterRunToLocation(point);
    }
    void combatRemoveCollisions() override
    {
        // OG-485: the Character's body (Character::removeCollisions 0x2f2b69).
        auto* body = cityCharacterBodyOf(playback, self);
        if (!body) meleeUnported("Character::removeCollisions 0x2f2b69 of a Character without a body");
        body->removeCollisions();
    }
    // Character::resetCollisions 0x2f3091 (164's end). OG-485: the body's filter restored (none without a body).
    void combatResetCollisions() override
    {
        if (auto* body = cityCharacterBodyOf(playback, self)) body->resetCollisions();
    }
    void combatHide() override { meleeUnported("Character::hide 0x2f31bd"); }
    void combatSetNpcHitByCar(bool hit) override // NPC::setHitByCar 0x2fef75
    {
        if (hit) { // OG-487: +356 |= 0x400, setVehicle(NULL), recordRanOverPed (cityNpcSetHitByCar)
            cityNpcSetHitByCar(playback, *self.melee);
            return;
        }
        if (self.melee->flags356 & 0x400u) {
            if (!self.pedestrian && !self.player) ++playback.fightNpcGetUps; // OG-487: the probe's count
            raiseNpcEvent(21, combatSelf());
            self.melee->flags356 &= ~0x400u;
        }
    }
    void combatShadowSetVisible(bool) override { meleeUnported("Character shadow setVisible"); }
    // OG-686: the thrown-out clips' end (Character::switchAnimation 0x2f6af1's 7, 8, 30..33) on a car's driver.
    void combatHijacked() override
    {
        if (!self.pedestrian) meleeUnported("Character::hijacked 0x2f64b9");
        cityPedestrianHijacked(*this);
    }
    void combatPositionInVehicle(bool) override { meleeUnported("Character::positionInVehicle 0x2f4a79"); }
    // OG-537: a crew pedestrian's exit clip end (Character::switchAnimation 0x2f6af1's 13 / 15); no other CityRender
    // Character is in a car here.
    void combatExitVehicle(bool left) override
    {
        if (!self.pedestrian) meleeUnported("Character::exitVehicle 0x2f6001");
        cityPedestrianExitVehicle(*this, left);
    }
    void combatGetInVehicle(bool) override { meleeUnported("Character::getInVehicle 0x2f390d"); }
    void combatCloseVehicleDoorFromInside(bool) override { meleeUnported("Character::closeVehicleDoorFromInside 0x2f1921"); }
    // OG-595: the end of the door clip 22 / 23 with +236 0x100000 (Character::switchMoveAnimation 0x2f661d).
    void combatThrowOutDriver(bool left) override { cityNpcThrowOutDriver(*this, left); }
    RetailCombatSeatVehicle& combatVehicle() override { meleeUnported("Character +188 vehicle"); }

    // ---- RetailNpcCombat (self)
    std::uint32_t& npcFlags356() override { return self.melee->flags356; }
    RetailCombatWeapon* npcWeaponField() override { return &weapon(); }
    // NPC::removeAndDestroyWeapon: the hands' gun scenes go with the Weapon (no Weapon is left: Fists words).
    void npcRemoveAndDestroyWeapon() override { self.melee->weapon = {}; }
    // OG-422: WeaponManager::createWeapon 0x33172d (NPC::equipWeapon 0x2fe269 at 0x2fe302).
    void npcCreateWeapon(std::int32_t type) override { gun.create(type); }
    // OG-422: NPC +392: NPC::SetWeapon 0x2fda11's value from an NPCWeapon this session, else NPC::Load's record word.
    std::int32_t npcWeaponType() override
    {
        if (const auto set = playback.npcWeaponTypes.find(self.name); set != playback.npcWeaponTypes.end())
            return set->second;
        return record().fields[10];
    }
    // NPC +324 / +328: the model's l_h_weapon-node / r_h_weapon-node (NPC::Load's getSceneNodeFromName).
    void* npcLeftHand() override { return meleeNodeIndex(*self.actor, "l_h_weapon-node") ? &leftHand : nullptr; }
    void* npcRightHand() override { return meleeNodeIndex(*self.actor, "r_h_weapon-node") ? &rightHand : nullptr; }
    MeleeObject npcRememberedTarget() override { return tokenOf(self.melee->rememberedTarget); }
    void npcSetRememberedTarget(MeleeObject object) override
    {
        self.melee->rememberedTarget = object ? std::optional<std::string>{need(object).name} : std::nullopt;
    }
    // OG-497: NPC +312, which only NPC::notifyTargeted(true, character) 0x2fedad stores (PlayerTest::switchWeapon's
    // call on the Player's target: CityMeleeState::targetedByPlayer).
    MeleeObject npcTargetingCharacter() override
    {
        return self.melee->targetedByPlayer ? meleeToken(playback.playerCombat) : nullptr;
    }
    std::int32_t& npcAttackTime() override { return self.melee->attackTime; }
    std::int32_t& npcAttackDelay() override { return self.melee->attackDelay; }
    std::int32_t& npcAttackCount() override { return self.melee->attackCount; }
    std::int32_t& npcAttackLimit() override { return self.melee->attackLimit; }
    std::int32_t npcDelayMinimum() override { return record().fields[8]; }
    std::int32_t npcDelayMaximum() override { return record().fields[7]; }
    float& npcTurnStep() override { return self.melee->turnStep; }
    bool& npcRun436() override { return self.melee->run436; }
    std::int32_t npcCashDrop() override { return record().fields[2]; }
    std::int32_t npcDriverBehavior() override { return record().fields[5]; }
    void npcStoreTarget(MeleeObject object) override // Character +260's direct store (NPC::acquireTarget, the drops)
    {
        // OG-487: a car token names its car (with the maximum health a holder's store kept, or the live car's).
        if (const auto car = carObject(object)) {
            const auto* vehicle = car->live ? car->live : car->holder->vehicleTarget;
            const auto maxHealth = car->holder ? car->holder->vehicleTargetMaxHealth : car->live->getMaxHealth();
            self.melee->target.reset();
            self.melee->vehicleTarget = vehicle;
            self.melee->vehicleTargetMaxHealth = maxHealth;
            return;
        }
        self.melee->vehicleTarget = nullptr;
        self.melee->vehicleTargetMaxHealth = 0;
        self.melee->target = object ? std::optional<std::string>{need(object).name} : std::nullopt;
    }
    // NPC::SetTarget 0x3009d1 (vt+0xdc). OG-489: a SpawnPoint pedestrian's (NPC::notifyAttacked of a shot). OG-487: one
    // body for the pedestrians and the fight NPCs (cityNpcSetTarget: the cop's alert line, the +260 store, the +356
    // 0x2800 clear), a car target included (the controllers pass back the token of a car the NPC holds).
    void npcSetTarget(MeleeObject object) override
    {
        if (const auto car = carObject(object)) {
            if (car->live) npcSetTargetCar(*car->live);
            else npcSetTargetTo(car->holder->vehicleTarget, car->holder->vehicleTargetMaxHealth, std::nullopt);
            return;
        }
        npcSetTargetTo(nullptr, 0, object ? std::optional<std::string>{need(object).name} : std::nullopt);
    }
    // OG-595: NPC::goToVehicle 0x2fe169 (cityNpcGoToVehicle: the shared retailNpcGoToVehicle). `object` is a car, or the
    // player's token for the car the player sits in (objectVehicle). The NPC holds where it is, counted by reason, under
    // OPENGANGSTAR_OG560_NO_CAR_ARREST=1 and where a part of the pull-out has no owner.
    void npcGoToVehicle(MeleeObject object, bool left, bool run, bool force, bool flag) override
    {
        const auto hold = [&](const char* reason) { ++playback.vehicleApproachHolds[reason]; };
        if (cityOg560NoCarArrest()) return hold("OPENGANGSTAR_OG560_NO_CAR_ARREST=1");
        std::shared_ptr<CityVehiclePhysics> car;
        if (object) {
            const bool held = isPlayerVehicle(object) || (object == playerObject() && playback.playerSeatedInHeldCar());
            if (held) {
                if (!playback.playerStopDriving) return hold("no native PlayerTest to throw out (no player car clips)");
                playback.playerCarVehicle(opening, terrain);
                car = playback.vehicle->physics;
            } else if (const auto other = carObject(object); other && other->live) {
                car = terrain.heightmap->vehicleWorld().physicsOf(*other->live);
            } else {
                return hold("a car that left the world");
            }
            for (const int32_t clip : {22, 23, 26, 28})
                if (!self.actor->combatClips.count(clip)) return hold("no car door clips on the NPC's actor");
            if (!cityCharacterBodyOf(playback, self)) return hold("no Character body");
        }
        cityNpcGoToVehicle(*this, car, left, run, force, flag);
    }
    bool npcIsOutsideSearchRadius() override // NPC::isOutsideSearchRadius 0x2fd565
    {
        if (record().fields[0] != 5) return false;
        if (!self.melee->searchOrigin)
            throw std::logic_error("NPC::isOutsideSearchRadius 0x2fd565: " + self.name + "'s +360 was never stored.");
        const auto p = combatPosition(); // vt+0x30 at 0x2fd588
        const auto& o = *self.melee->searchOrigin;
        const float dx = p[0] - o[0], dy = p[1] - o[1], dz = p[2] - o[2];
        return (dx * dx + dy * dy) + dz * dz > static_cast<float>(record().fields[9]);
    }
    // OG-489: Character::die 0x2f2d95 (retailCharacterDie) over this body.
    void npcCharacterDie(bool animate) override;
    void npcSetDestination(const RetailCombatPoint& point, std::int32_t limit) override // Character::setDestination
    {
        self.melee->destination = point;
        self.melee->destinationLimitSquared = limit * limit;
    }
    // OG-439: NPC::wait 0x2fd735 (GuardController state 2): alive, setAnimation(getSpecificAnimation(165), 1, loop),
    // +352 = 0, +348 = duration, +356 = (+356 & ~0x17) | 8. 0x40 stays: NPC::Update's attack branch keeps precedence
    // over the wait branch until something clears it.
    void npcWait(std::int32_t duration)
    {
        if (combatIsDead()) return;
        combatSetAnimation(combatSpecificAnimation(165), 1.f, true, false, false);
        self.melee->waitElapsed = 0;
        self.melee->waitDuration = duration;
        self.melee->flags356 = (self.melee->flags356 & ~0x17u) | 8u;
    }
    // OG-439: NPC::Stop 0x2fd821: Character::Stop 0x2f1d3d (LevelObject::Stop is empty; the +236 mode byte becomes 1;
    // setAnimation(getSpecificAnimation(212), 1, no loop): context 1 gives 41 civil_man_walk_to_idle), then +356 &= ~3.
    void npcStop()
    {
        self.melee->movementFlags = (self.melee->movementFlags & 0xffffff00u) | 1u;
        combatSetAnimation(combatSpecificAnimation(212), 1.f, false, false, false);
        self.melee->flags356 &= ~3u;
    }
    void npcCharacterRunToLocation(const RetailCombatPoint& point) override // Character::runToLocation 0x2f3fa5
    {
        const auto animation = self.melee->clock.animation;
        if (combatIsDead() || ((animation == -1 && self.melee->lastAnimation != -1) || animation == 162)) return;
        self.melee->movementFlags = (self.melee->movementFlags & 0xffffff00u) | 4;
        npcTurnToward(point);
        combatSetAnimation(combatSpecificAnimation(188), 1.f, true, true, false);
    }
    void npcCharacterWalkToLocation(const RetailCombatPoint& point) // OG-595: Character::walkToLocation 0x2f400d
    {
        if (combatIsDead()) return;
        self.melee->movementFlags = (self.melee->movementFlags & 0xffffff00u) | 2;
        npcTurnToward(point);
        combatSetAnimation(combatSpecificAnimation(202), 1.f, true, true, false);
    }
    void npcTurnToward(const RetailCombatPoint& point) override // Character::turnToward 0x2f3e99
    {
        struct Heading final : RetailActorHeadingHost {
            MeleeNpc& n;
            explicit Heading(MeleeNpc& npc) : n(npc) {}
            RetailActorHeadingPoint getPosition() override { return n.combatPosition(); }
            RetailActorHeadingPoint getRight() override { return n.combatRight(); }
            RetailActorHeadingPoint getFront() override { return n.combatFront(); }
            RetailActorHeadingQuaternion getRotation() override { return n.combatRotation(); }
            void setRotation(const RetailActorHeadingQuaternion& q) override { n.combatSetRotation(q); }
        } heading{*this};
        retailActorTurnTowardPoint(heading, point);
    }

    // ---- RetailCharacterCombatHost / RetailNpcCombatHost
    std::int32_t combatRand48() override
    {
        if (!playback.random48)
            throw std::logic_error("CityPlayback melee AI: lrand48 has no application RetailRandom48 stream.");
        return static_cast<std::int32_t>(playback.random48->lrand48());
    }
    void combatPlaySound(std::int32_t id) override { playback.meleeSounds.push_back(id); }
    std::uint32_t combatRealTime() override { return playback.meleeRealTimeMs; }
    // OG-487: a car (a car target, a CastRay hit, the player's occupied car) is LevelObject::s_type 3 (a Vehicle).
    std::int32_t objectCategory(MeleeObject object) override
    {
        if (carObject(object) || isPlayerVehicle(object)) return 3;
        return meleeCategory(need(object));
    }
    RetailCombatPoint objectPosition(MeleeObject object) override
    {
        if (const auto car = carObject(object)) { // OG-487: the car's LevelObject::GetPosition
            if (!car->live)
                throw std::logic_error("OG-487: LevelObject::GetPosition of a car target that left the vehicle world (the "
                                       "original's despawned pooled Vehicle keeps a position the port no longer has).");
            return car->live->getPosition();
        }
        if (isPlayerVehicle(object)) return playback.vehicle->position; // OG-595: canSee's
        const auto b = need(object);
        if (b.player && playback.playerSeatedInHeldCar()) return playback.vehicle->position; // OG-635: else his own
        return nodePosition(playback, b);
    }
    std::int32_t objectAnimation(MeleeObject object) override { return objectAnimationOf(need(object)); }
    bool objectIsDead(MeleeObject object) override
    {
        // OG-487: a car target's Vehicle::isDead 0x307b71 (health +0x398 <= 0); a car that left the world is the
        // despawned pooled Vehicle Vehicle::OnDespawn repaired (0x310ea4): alive.
        if (const auto car = carObject(object)) return car->live && car->live->isDead();
        return *need(object).health <= 0;
    }
    std::uint32_t objectFlags4(MeleeObject object) override
    {
        // OG-487: a car's LevelObject +4 (Character::shoot's test of a CastRay hit that is not GetPlayer()'s vehicle).
        if (const auto car = carObject(object); car && car->live) return car->live->flags();
        const auto b = need(object);
        if (b.player) meleeUnported("LevelObject +4 of the Player");
        return b.melee->flags4 | (b.opponent && b.opponent->taggedForKill ? 4u : 0u); // NPC::tagForKill sets 4
    }
    std::int32_t objectFaction(MeleeObject object) override
    {
        const auto b = need(object);
        if (b.opponent && b.opponent->faction) return *b.opponent->faction;
        if (!b.actor->npcRecord) meleeUnported("NPC +424 of an object without an NPC record");
        return b.actor->npcRecord->fields[4];
    }
    void objectPunched(MeleeObject object, std::int32_t animation, std::int32_t damage, MeleeObject attacker) override;
    // OG-672: Character::punch 0x2f72b6's vt+0x84 on a car: Vehicle::applyDamage 0x30a2e1(5, attacker, true). It tests
    // neither isDead nor the lock (Vehicle::shooted's tests, objectShooted).
    void objectApplyDamage(MeleeObject object, std::int32_t amount, MeleeObject, bool) override
    {
        if (isPlayerVehicle(object)) {
            playback.vehicle->applyDamage(amount);
        } else if (const auto car = carObject(object)) {
            if (!car->live) meleeUnported("Vehicle::applyDamage of a car target that left the vehicle world");
            car->live->applyDamage(amount);
        } else {
            meleeUnported("LevelObject::applyDamage from a punch on an object that is neither a Character nor a car");
        }
        ++playback.vehiclePunches;
    }
    void objectShooted(MeleeObject object, std::int32_t amount, MeleeObject source) override;
    bool castRay(MeleeObject shooter, const RetailCombatPoint& start, const RetailCombatPoint& direction,
                 RetailCombatPoint& point, RetailCombatPoint& normal, MeleeObject& object) override
    {
        return castRay(shooter, start, direction, point, normal, object, false);
    }
    // OG-504: LevelObject::CastRay 0x3179d5 with its `detailed` argument (PlayerTest::snipe 0x30577d passes true;
    // Character::shoot's and canSeeLevelObject's rays pass false).
    bool castRay(MeleeObject shooter, const RetailCombatPoint& start, const RetailCombatPoint& direction,
                 RetailCombatPoint& point, RetailCombatPoint& normal, MeleeObject& object, bool detailed);
    bool canSee(MeleeObject self, MeleeObject other, RetailCombatPoint& point);
    MeleeObject playerObject() override { return playback.player ? meleeToken(playback.playerCombat) : nullptr; }
    // OG-422: PlayerTest::getVehicle 0x301231: the occupied CityPlayback car (no LevelObject of its own here: an
    // identity Character::shoot compares the hit with).
    MeleeObject playerVehicle() override
    {
        return playback.playerSeatedInHeldCar() ? reinterpret_cast<MeleeObject>(&*playback.vehicle) : nullptr;
    }
    // PlayerTest +372: the door animation of the player's car entry or exit (feedCityPlayerDoorAnimation). OG-595: the native
    // PlayerTest's word where the renderer binds it: a player being thrown out (14, 15, 16) or jumping out is not punched
    // (Character::punch 0x2f73d0), and nothing replaces their clip before its end gives the controls back.
    std::int32_t playerUnknown372() override
    {
        if (playback.playerCarState372 && !cityOg560NoCarArrest()) return playback.playerCarState372();
        return playback.vehicle && playback.vehicle->doorAction ? 1 : 0;
    }
    std::uint32_t playerFlags240() override { meleeUnported("PlayerTest +240 (seat completion)"); }
    // OG-457: Character::switchCombatAnimation 0x2f517d's 164 end on the player: PlayerTest +lastHitVehicle = 0 and
    // +384[0] = 0. OG-485: the words ContactListener::Add's characterVehicle and Character::hitByCar set on the
    // player's body record and the playback.
    void playerClearHitByCar() override
    {
        playback.playerHitByCar = false;
        if (playback.characterBodies && playback.characterBodies->player && playback.characterBodies->player->body)
            playback.characterBodies->player->body->clearHitByVehicle();
    }
    // OG-423: Factions::s_factions, the renderer's table (CityPlayback::factions).
    const RetailFactions& factions() override
    {
        if (!playback.factions) meleeUnported("Factions::s_factions without the renderer's table");
        return *playback.factions;
    }
    // OG-422: CameraManager::getPosition 0x331ff1 / getLookAt 0x332001 (the renderer's last camera update).
    RetailCombatPoint cameraPosition() override
    {
        if (!playback.cameraPosition) meleeUnported("CameraManager::getPosition without a camera update");
        return *playback.cameraPosition;
    }
    RetailCombatPoint cameraLookAt() override
    {
        if (!playback.cameraLookAt) meleeUnported("CameraManager::getLookAt without a camera update");
        return *playback.cameraLookAt;
    }
    // CHudManager's hit warning (the side the shot came from): recorded, and drawn by CityRender's HUD (OG-431).
    void hitWarning(std::int32_t side) override
    {
        playback.hitWarning = side;
        playback.hitWarnings.push_back(side); // OG-431: CityRender's CHudManager HitWarning::hit
    }
    // OG-457: CControlManager::unlock 0x32d445 (the player's 164 end, 0x2f555a). OG-461: it clears the lock word too.
    void controlUnlock() override { playback.controlUnlock(); }
    // OG-686: clip 164's end after Character::hijacked (+236 0x40000000): the thrown out driver's controller, state 9.
    void addNpcAi(MeleeObject object, std::int32_t state) override
    {
        if (!self.pedestrian || object != combatSelf()) meleeUnported("AIManager::addAI(NPC*) 0x340455");
        playback.addPedestrianAi(opening, terrain, *self.pedestrian, static_cast<uint32_t>(state));
    }
    void addVehicleAi(MeleeObject, std::int32_t) override { meleeUnported("AIManager::addAI(Vehicle*) 0x340305"); }
    // OG-423: EventManager::raise(EvNPC(state, npc)) to the fight NPCs' AIManager controllers (CityFightAi).
    void raiseNpcEvent(std::int32_t state, MeleeObject npc) override;
    void raiseNpcDespawn(MeleeObject) override { meleeUnported("EvNPCDespawn"); }
    // OG-668: Character::showBloodSplash 0x2f30d5's scene calls on the one m_bloodSplash scene.
    void* grabBloodSplash(std::int32_t pool) override { return splash.grab(pool); }
    void setMaterialFlag(void* node, std::uint32_t flag, bool value) override { splash.setMaterialFlag(node, flag, value); }
    void addToRoot(void* node) override { splash.addToRoot(node); }
    // NPC::attachWeaponToHand 0x2fd4bd shows the hand and its gun through the same call. Their one visible state is the
    // equipped Weapon: CityCombatDraw draws its gun, shown, in the hand node (CityArmedHand).
    void setNodeVisible(void* node, bool visible) override
    {
        if (node == &leftHand || node == &rightHand || node == weapon().sceneNode() || node == weapon().secondaryNode()) {
            if (!visible) meleeUnported("ISceneNode::setVisible(false) of a hand or its gun");
            return;
        }
        splash.setVisible(node, visible);
    }
    void setNodePosition(void* node, const RetailCombatPoint& position) override
    {
        playback.bloodSplash = position;
        splash.setPosition(node, position);
    }
    void updateNodeAbsolutePosition(void* node, bool recursive) override { splash.updateAbsolutePosition(node, recursive); }
    bool restartBloodSplashTimeline(void* node) override { return splash.restartTimeline(node); }
    MeleeObject attackableTarget(MeleeObject npc) override;
    // The hand nodes' children (NPC::attachWeaponToHand 0x2fd4bd): CityCombatDraw hangs the equipped Weapon's gun from the
    // hand itself (CityArmedHand), so there is no child list to change here.
    void handRemoveAll(void*) override {}
    void handAddChild(void*, void*) override {}
    std::int32_t unarmedRange() override { return fists.range(); }
    std::int32_t objectHealth(MeleeObject object) override
    {
        // OG-487: a car target's Vehicle health (+0x398); a car that left the world: Vehicle::repair's getMaxHealth.
        if (const auto car = carObject(object)) return car->live ? car->live->getHealth() : car->holder->vehicleTargetMaxHealth;
        return *need(object).health;
    }
    MeleeObject objectVehicle(MeleeObject object) override
    {
        // The player's car stands for its seat (npcGoToVehicle takes the token back to the car). OG-595: an NPC in a car
        // (a crew officer, a driver) by the car's own identity.
        if (const auto b = need(object); b.pedestrian && (b.melee->movementFlags & 0x400u)) {
            const auto& npc = cityPedestrianOf(playback, b);
            if (const auto car = npc.inVehicle ? npc.vehicle.lock() : nullptr) return &car->vehicle();
        }
        return need(object).player && playback.playerSeatedInHeldCar() ? playerObject() : nullptr;
    }
    std::uint32_t objectMovementFlags(MeleeObject object) override
    {
        const auto b = need(object);
        if (b.player) return playback.vehicle && playback.vehicle->occupied ? 0x400u : 0u; // Character +236 bit 0x400
        return b.melee->movementFlags;
    }
    // OG-487: Vehicle::getDriver of a car target (Vehicle +0x2b8, the setDriver store; NPC::attackCurrentTarget's
    // driverless test). A car that left the world: the despawned pooled Vehicle's driver is not known to the port.
    MeleeObject vehicleDriver(MeleeObject object) override
    {
        if (isPlayerVehicle(object)) return playerObject(); // OG-595: canSee's (playerSeatedInHeldCar)
        const auto car = carObject(object);
        if (!car) meleeUnported("Vehicle::getDriver of a LevelObject that is no car");
        if (!car->live) meleeUnported("Vehicle::getDriver of a car target that left the vehicle world");
        return const_cast<RetailLevelObject*>(car->live->driverObject());
    }
    // OG-489: NPC::die 0x2ff044..0x2ff050: EvNPCDeath {17, 0, npc} raised through the session's AIManager EventManager
    // (AIManager::onEvent 0x34019d's removeNpcTarget; the WantedLevelManager does not attach 17).
    void raiseNpcDeath(MeleeObject npc) override;
    // OG-490: Item::drop(int, vector3d, int) 0x2fc851 on CityRender's path: the renderer's item world (CityItemDrops).
    void dropItem(std::int32_t metatype, const RetailCombatPoint& position, std::int32_t amount) override
    {
        if (!playback.itemDrops)
            throw std::logic_error("OG-490: Item::drop 0x2fc851 (metatype " + std::to_string(metatype) +
                                   ") with no CityRender item world bound (CityPlayback::itemDrops).");
        playback.itemDrops->dropItem(metatype, position, amount);
        ++playback.droppedItemCount;
    }
    // OG-532: NPC::_arrest 0x2fd6c1's PlayerTest reads and stores. +417 (ldrb [GetPlayer(), #0x1a1], 0x2fd6ca): the
    // PlayerTest ctor 0x303700 stores 0 there (literal 0x303a30) and no other function of the library reads or writes
    // the byte (the only other 0x1a1 literal of the game code is _arrest's own, 0x2fd6ec), so it is always clear.
    bool playerUnknown417() override { return false; }
    // +424 (strb [GetPlayer(), #0x1a8], 0x2fd6e8): CityPlayback::playerArrested.
    void setPlayerUnknown424(bool value) override
    {
        playback.playerArrested = value;
        if (value) ++playback.npcArrests;
    }
    // PlayerTest::_SetTarget(NULL, true) 0x301261 (0x2fd6de): the lock target goes as in CityPlayback::clearPlayerTarget
    // (Stop's and Respawn's _SetTarget); targetLocked / lockRequested and Lock::setTarget(NULL) are that lock's; the camera
    // test (changeCamera true) and the payphone attacker's lock are the CityRender's part (arrestClearPlayerTargetScene).
    // OG-605: the old target's NPC::notifyTargeted(false) (0x301302..0x301308, a category-5 target only) comes first, in
    // clearPlayerTarget, over this NPC's opening and terrain; +0x108's payphone half is CityRender::payphoneTargetLocked
    // (arrestPayphoneTargetLocked, read before the scene part clears it).
    void playerClearTarget() override
    {
        if (!playback.arrestClearPlayerTargetScene || !playback.arrestPayphoneTargetLocked)
            meleeUnported("PlayerTest::_SetTarget(NULL, true) 0x301261 (NPC::_arrest) without the CityRender camera part");
        playback.clearPlayerTarget(opening, terrain, playback.arrestPayphoneTargetLocked());
        playback.arrestClearPlayerTargetScene();
    }

    // ---- RetailAiNpcCore (NPC::attackTarget(LevelObject*) 0x2fe339)
    void setCoreTarget(RetailAiObject object) override { npcSetTarget(object); }
    RetailAiObject coreTarget() override { return combatTarget(); }
    std::uint32_t& coreFlags356() override { return self.melee->flags356; }
    void setAttackState452(bool value) override { self.melee->attackState452 = value; }
    void equipWeapon(bool force, bool swap) override { retailNpcEquipWeapon(context(), force, swap); }
    void acquireTarget() override { retailNpcAcquireTarget(context()); }
    void raiseNpcEvent(std::int32_t state) override { raiseNpcEvent(state, combatSelf()); }

    CityPlayback& playback;
    const CityOpening& opening;
    const CityTerrain& terrain;
    MeleeBody self;
    MeleeFists fists;
    MeleeGun gun;
    char leftHand = 0, rightHand = 0; // NPC +324 / +328 scene node identities
    RetailCharacterGlobals characterGlobals;
    CityBloodSplash& splash; // OG-668: Character's statics, shared by every Character
};

// NPC::notifyAttacked 0x2fed45 (from NPC::applyDamage 0x2fed91): SetTarget(source) (vt+0xdc) when there is one, then
// EventManager::raise(EvNPC 9) (OG-423: to the AIManager controllers; a GuardController in state 3, 10, 2 or 1 goes
// to state 8, NPC::attackTarget(target); an NPC without a controller only keeps the new target).
void meleeNotifyAttacked(MeleeNpc& world, MeleeBody& v, MeleeObject source)
{
    MeleeNpc victim(world.playback, world.opening, world.terrain, v);
    if (source) victim.npcSetTarget(source);
    victim.raiseNpcEvent(9, victim.combatSelf());
}

// OG-487: NPC::notifyAttacked 0x2fed45 with a car source (Character::hitByCar's NPC::applyDamage): SetTarget(the car)
// (MeleeNpc::npcSetTargetCar: the player's held car is the player), then EvNPC 9.
void meleeNotifyAttackedByCar(MeleeNpc& victim, RetailVehicle& car)
{
    victim.npcSetTargetCar(car);
    victim.raiseNpcEvent(9, victim.combatSelf());
}

// NPC::applyDamage 0x2fed91's damage on a fight NPC or the payphone attacker: only with LevelObject +4 bit 2 (0x2fed96;
// a fight body tagged for kill has it), health -= amount, held at 0 (CityRender's fight NPC words: a mission's kill
// test reads health 0). Returns whether it applied (the caller's NPC::notifyAttacked follows). OG-487: one body for
// Character::punched's, Character::shooted's and Character::hitByCar's damage.
bool meleeNpcApplyDamage(MeleeBody& v, std::int32_t amount)
{
    const auto flags4 = v.melee->flags4 | (v.opponent && v.opponent->taggedForKill ? 4u : 0u);
    if (!(flags4 & 4u)) return false;
    *v.health -= std::clamp(amount, 0, std::max(*v.health, 0));
    return true;
}

// Character::punched 0x2f6c45 on a victim body (the player or a fight opponent).
void meleePunched(MeleeNpc& world, MeleeBody victim, int32_t animation, int32_t damage, MeleeObject attacker)
{
    struct Victim final : RetailCharacterPunchedVictim {
        MeleeNpc& world;
        MeleeBody& v;
        MeleeObject attacker;
        Victim(MeleeNpc& w, MeleeBody& b, MeleeObject a) : world(w), v(b), attacker(a) {}
        std::uint32_t movementFlags() override
        {
            // Character +236 bit 0x10000: the player seated in its car.
            auto& playback = world.playback;
            if (v.player) return playback.vehicle && playback.vehicle->occupied ? 0x10000u : 0u;
            return v.melee->movementFlags;
        }
        void applyDamage(std::int32_t amount, RetailLevelObject*, bool) override
        {
            if (v.player) {
                world.playback.damagePlayer(amount); // PlayerTest::applyDamage (armor first)
                return;
            }
            // NPC::applyDamage: only with LevelObject +4 bit 2, then notifyAttacked (SetTarget(source), EvNPC 9).
            if (meleeNpcApplyDamage(v, amount)) meleeNotifyAttacked(world, v, attacker);
        }
        bool isPlayer() override { return v.player; }
        std::int32_t lrand48() override { return world.combatRand48(); }
        std::int32_t driverBehavior() override
        {
            if (!v.actor->npcRecord) throw std::logic_error("Character driverBehavior (+240) read before any write.");
            return v.actor->npcRecord->fields[5];
        }
        void setAnimation(std::int32_t id) override { meleeSetAnimation(v, id, 1.f, false, false, false); }
        void playSound(std::int32_t id) override { world.playback.meleeSounds.push_back(id); }
        std::int32_t tableCategory() override { return meleeCategory(v); }
        void raiseNpcEvent8() override // EvNPC 8 of a category-5 victim (OG-423: to the AIManager controllers)
        {
            MeleeNpc victim(world.playback, world.opening, world.terrain, v);
            victim.raiseNpcEvent(8, victim.combatSelf());
        }
        std::int32_t npcCategory428() override { return v.actor->npcRecord ? v.actor->npcRecord->fields[0] : 0; }
        void raisePlayerEvent(std::int32_t) override {}
        // The lock billboard (HUD) is not drawn by CityRender's lock (open item).
        bool lockTargetsSelf() override { return false; }
        void activateLockBillboard() override {}
    } punched{world, victim, attacker};
    retailCharacterPunched(punched, animation, damage, attacker);
}

void MeleeNpc::objectPunched(MeleeObject object, std::int32_t animation, std::int32_t damage, MeleeObject attacker)
{
    meleePunched(*this, need(object), animation, damage, attacker);
}

// OG-422: Character::shooted 0x2f6b31 (retailCharacterShooted) on a victim body: the player (PlayerTest::applyDamage
// 0x30142d, armour first, then sound 129; no player animation) or a fight opponent (NPC::applyDamage, then 162 when
// down, else 84 / 85 by lrand48 & 1).
void meleeShooted(MeleeNpc& world, MeleeBody victim, int32_t amount, MeleeObject source)
{
    struct Victim final : RetailCharacterShootedVictim {
        MeleeNpc& world;
        MeleeBody& v;
        Victim(MeleeNpc& w, MeleeBody& b) : world(w), v(b) {}
        bool isDying() override { return v.melee->clock.animation == 86 || v.melee->clock.animation == 175; }
        std::int32_t currentAnimation() override { return world.objectAnimationOf(v); }
        bool isDead() override { return *v.health <= 0; }
        std::uint32_t movementFlags() override
        {
            // Character +236 bit 0x10000: the player seated in its car.
            auto& playback = world.playback;
            if (v.player) return playback.vehicle && playback.vehicle->occupied ? 0x10000u : 0u;
            return v.melee->movementFlags;
        }
        void applyDamage(std::int32_t amount, RetailLevelObject* source, bool) override
        {
            if (v.player) {
                world.playback.damagePlayer(amount); // PlayerTest::applyDamage 0x30142d (armour first)
                return;
            }
            // NPC::applyDamage: only with LevelObject +4 bit 2, then notifyAttacked (SetTarget(source), EvNPC 9).
            if (meleeNpcApplyDamage(v, amount)) meleeNotifyAttacked(world, v, source);
        }
        bool isPlayer() override { return v.player; }
        bool isDown() override
        {
            return (v.melee->clock.animation == -1 && v.melee->lastAnimation != -1) || v.melee->clock.animation == 162;
        }
        std::int32_t lrand48() override { return world.combatRand48(); }
        void setAnimation(std::int32_t id) override { meleeSetAnimation(v, id, 1.f, false, false, false); }
        void playSound(std::int32_t id) override { world.playback.meleeSounds.push_back(id); }
        // The lock billboard (HUD) is not drawn by CityRender's lock (open item).
        bool lockTargetsSelf() override { return false; }
        void activateLockBillboard() override {}
    } shooted{world, victim};
    if (victim.pedestrian) ++world.playback.pedestrianShotHits; // OG-489
    retailCharacterShooted(shooted, amount, source);
}

void MeleeNpc::objectShooted(MeleeObject object, std::int32_t amount, MeleeObject source)
{
    if (self.player) ++playback.playerShotHits; // OG-496: a Player shot's Vehicle::shooted / Character::shooted
    // OG-487: Character::shoot's hit on a car (category 3): vt+0x9c Vehicle::shooted 0x308e81: dead (vt+0x54 isDead)
    // returns; else vt+0x84 Vehicle::applyDamage 0x30a2e1(amount, source, false), then Lock::getInstance() +4 == this
    // sets the billboard byte (0x308ea8..0x308eb6): CityRender's lock (locoLockTarget) names only a fight Character, so
    // never a car. The player's occupied car is the CityPlayback car, whose Vehicle::applyDamage is
    // CityVehiclePose::applyDamage (OG-426's seated branch).
    if (isPlayerVehicle(object)) {
        auto& car = *playback.vehicle;
        if (cityVehicleIsDead(car)) return;
        car.applyDamage(amount);
        return;
    }
    if (const auto car = carObject(object)) {
        if (!car->live) meleeUnported("Vehicle::shooted of a car target that left the vehicle world");
        if (car->live->isDead()) return;
        car->live->applyDamage(amount);
        return;
    }
    meleeShooted(*this, need(object), amount, source);
}

// OG-422: LevelObject::CastRay 0x3179d5 (retailLevelObjectCastRay, detailed false: Character::shoot 0x2f5b0a) in
// PhysicAttributes::s_world. The Characters' Box2D bodies are the original's (Character::initPhysics: a 0.5 m circle,
// category 2 for the player and 4 otherwise, its node the skinned mesh box), made for this one ray for the player on
// foot and every live fight Character, and destroyed after it: CityPlayback keeps no Character body between frames.
// The shooter's PhysicAttributes slot 0 is a one-slot controller selected (initializeSelected) on the shooter's
// ground triangle for IntersectSegmentWithHeightMap; no edge bodies are refreshed for it. The player's car has no
// body here (a shot at a seated player meets only the height map: open item).
// OG-423: the same per-ray world for LevelObject::canSeeLevelObject 0x317381 (retailLevelObjectCanSeeLevelObject:
// NPC::_detect 0x2ff181 of a GuardController's NPC): the bodies and the one-slot PhysicAttributes of `self`.
bool meleeRayWorld(MeleeNpc& npc, MeleeObject shooter, const std::function<bool(RetailRaycastHost&)>& ray)
{
    auto& playback = npc.playback;
    const auto& opening = npc.opening;
    const auto& terrain = npc.terrain;
    if (!terrain.heightmap) meleeUnported("LevelObject::CastRay 0x3179d5 without PhysicAttributes::s_heightmap");
    auto& context = *terrain.heightmap;
    auto& world = context.physicAttributesWorld();
    struct Body {
        MeleeObject object = nullptr;
        RetailPhysicsOwnerState owner{};
        std::unique_ptr<RetailPhysicsBodyData> data;
        b2Body* body = nullptr;
        // OG-485: a Character with a persistent body (CityPlayback::characterBodies) takes the ray with it: its owner.
        const RetailPhysicsOwnerState* persistent = nullptr;
        const RetailPhysicsOwnerState* identity() const { return persistent ? persistent : &owner; }
    };
    struct Bodies {
        b2World& world;
        std::vector<std::unique_ptr<Body>> entries;
        ~Bodies()
        {
            for (auto& entry : entries)
                if (entry->body) world.DestroyBody(entry->body);
        }
    } bodies{world, {}};
    // OG-485: the persistent bodies, each placed at a pose another owner moved (Character::SetPosition) and given its
    // skinned box (the FindAMesh node's transformedBoundingBox the ray reads). OG-487: a body whose collisions are
    // removed too (a fight NPC down after a car hit, the seated player's): LevelObject::CastRay 0x3179d5 tests the shape
    // filter only for the player's side and reads the owner's s_type of every shape with a node its segment meets, and
    // canSeeLevelObject skips a zero filter by itself.
    std::map<MeleeObject, CityCharacterBodies::Entry*> persistent;
    if (auto* characters = playback.characterBodies.get()) {
        const auto note = [&](CityCharacterBodies::Entry* e) {
            if (!e || !e->body || !e->body->alive()) return;
            const auto b = cityCharacterMeleeBody(*characters, *e);
            if (!b || !b->actor) return;
            e->sync();
            e->box = meleeBodyBounds(*b);
            e->body->setVertical(b->pose->position[2], 0.f, e->box.lowerCm, e->box.upperCm);
            persistent[meleeToken(*b->melee)] = e;
        };
        note(characters->player.get());
        for (auto& [name, e] : characters->npcs) note(e.get());
        // OG-489: the SpawnPoint pedestrians' bodies (a shot meets them: Character::shoot's shooted / notifyAttacked).
        for (auto& [slot, e] : characters->pedestrians) note(e.get());
    }
    const auto add = [&](MeleeObject token) {
        const auto b = npc.need(token);
        auto entry = std::make_unique<Body>();
        entry->object = token;
        if (const auto found = persistent.find(token); found != persistent.end()) {
            entry->persistent = &found->second->body->owner();
            persistent.erase(found);
            bodies.entries.push_back(std::move(entry));
            return;
        }
        entry->owner = {b.player ? 8 : 5, b.pose->position[2], 0, 0};
        entry->data = std::make_unique<RetailPhysicsBodyData>(
            RetailPhysicsBodyData{&entry->owner, meleeBodyBounds(b), {0, 0, 0, 0}, false});
        b2BodyDef definition;
        definition.position.Set(b.pose->position[0] / 100.f, b.pose->position[1] / 100.f);
        definition.allowSleep = false;
        entry->body = world.CreateBody(&definition);
        if (!entry->body) throw std::runtime_error("CastRay: could not allocate a Character body.");
        b2CircleDef circle;
        circle.localPosition.Set(0, 0);
        circle.radius = .5f;
        circle.density = 1.f;
        circle.friction = .3f;
        circle.restitution = 0.f;
        circle.isSensor = false;
        circle.filter.categoryBits = b.player ? 2 : 4;
        circle.filter.maskBits = 0xffff;
        circle.filter.groupIndex = static_cast<int16>(b.player && playback.playerPhysicAttributesController()
                                                          ? playback.playerPhysicAttributesController()->groupIndex()
                                                          : 0);
        if (!entry->body->CreateShape(&circle)) throw std::runtime_error("CastRay: could not allocate a circle.");
        entry->body->SetUserData(entry->data.get());
        bodies.entries.push_back(std::move(entry));
    };
    if (playback.player && playback.playerHealth > 0 && !(playback.vehicle && playback.vehicle->occupied))
        add(npc.playerObject());
    for (auto& [name, opponent] : playback.locoOpponents)
        if (!opponent.disabled && opponent.health > 0 && meleeActorNamed(opening, name)) add(meleeToken(opponent.melee));
    if (playback.payphonePursuer && playback.payphoneAttack && playback.payphoneOpponentHealth > 0)
        add(meleeToken(playback.payphoneMelee));
    // OG-485: a persistent body the ray may meet without being one of the above (the dead player's).
    for (const auto& [token, e] : persistent) {
        auto entry = std::make_unique<Body>();
        entry->object = token;
        entry->persistent = &e->body->owner();
        bodies.entries.push_back(std::move(entry));
    }

    const auto shooterBody = npc.need(shooter);
    RetailHeightController attributes(context.heightTerrain(), world, 1, nullptr);
    if (shooterBody.pose->groundTriangle)
        attributes.initializeSelected(0, terrain.groundNavigation.at(*shooterBody.pose->groundTriangle),
                                      shooterBody.pose->position);
    struct Host final : RetailRaycastHost {
        MeleeNpc& npc;
        b2World& physics;
        Bodies& bodies;
        MeleeObject shooter;
        RetailHeightController& attributes;
        Host(MeleeNpc& n, b2World& w, Bodies& b, MeleeObject s, RetailHeightController& a)
            : npc(n), physics(w), bodies(b), shooter(s), attributes(a)
        {
        }
        static MeleeObject token(RetailRayObject object)
        {
            return reinterpret_cast<MeleeObject>(const_cast<void*>(object));
        }
        b2World& world() override { return physics; }
        RetailHeightPoint position(RetailRayObject object) override { return npc.objectPosition(token(object)); }
        std::int32_t category(RetailRayObject object) override { return npc.objectCategory(token(object)); }
        RetailHeightController& physicAttributes(RetailRayObject object) override
        {
            if (token(object) != shooter) meleeUnported("CastRay: PhysicAttributes of another Character");
            return attributes;
        }
        const RetailPhysicsOwnerState* ownerIdentity(RetailRayObject object) override
        {
            for (const auto& entry : bodies.entries)
                if (entry->object == token(object)) return entry->identity();
            // OG-595: a car (0x317560: the hit body's owner == `other` is skipped), the player's by its own token.
            if (cityOg560NoCarArrest()) return nullptr;
            if (npc.isPlayerVehicle(token(object)))
                return npc.playback.vehicle->physics ? &npc.playback.vehicle->physics->vehicle().ownerIdentity() : nullptr;
            if (const auto car = npc.carObject(token(object)); car && car->live) return &car->live->ownerIdentity();
            return nullptr;
        }
        RetailRayObject ownerObject(const RetailPhysicsOwnerState& owner) override
        {
            for (const auto& entry : bodies.entries)
                if (entry->identity() == &owner) return entry->object;
            // OG-487: a car of the vehicle world (PhysicAttributes::s_world holds the cars' bodies, OG-435): its Vehicle.
            // The player's occupied car is PlayerTest::getVehicle's identity (MeleeNpc::playerVehicle), as Character::shoot
            // compares it.
            if (auto* car = npc.terrain.heightmap ? npc.terrain.heightmap->vehicleWorld().vehicleOfOwner(owner) : nullptr) {
                auto& playback = npc.playback;
                if (playback.vehicle && playback.vehicle->physics && car == &playback.vehicle->physics->vehicle() &&
                    npc.playerVehicle())
                    return npc.playerVehicle();
                return meleeVehicleToken(car);
            }
            // OG-489: every Character body of the world is an entry (the SpawnPoint pedestrians' too).
            throw std::logic_error("CastRay: a body owner that is no CityPlayback Character.");
        }
        // OG-487: LevelObject::canSeeLevelObject 0x317381's driver compare (0x317758) for a car `other` (a car target):
        // Vehicle::getDriver (MeleeNpc::vehicleDriver).
        RetailRayObject vehicleDriver(RetailRayObject object) override { return npc.vehicleDriver(token(object)); }
        RetailRayObject player() override { return npc.playerObject(); }
        RetailRayObject playerVehicle() override { return npc.playerVehicle(); }
        RetailRayObject lockTarget() override
        {
            // Lock +4: the lock _SetTarget set, unless Character::die cleared it (OG-507: lockTargetDied).
            const auto& lock = npc.playback.locoLockTarget;
            return lock && npc.playback.lockTargetDied != lock ? npc.tokenOf(lock) : nullptr;
        }
    } host{npc, world, bodies, shooter, attributes};
    return ray(host);
}

bool MeleeNpc::castRay(MeleeObject shooter, const RetailCombatPoint& start, const RetailCombatPoint& direction,
                       RetailCombatPoint& point, RetailCombatPoint& normal, MeleeObject& object, bool detailed)
{
    return meleeRayWorld(*this, shooter, [&](RetailRaycastHost& host) {
        RetailRayObject hit = nullptr;
        const bool clear = retailLevelObjectCastRay(host, shooter, start, direction, point, normal, hit, detailed);
        object = reinterpret_cast<MeleeObject>(const_cast<void*>(hit));
        return clear;
    });
}

// OG-423: LevelObject::canSeeLevelObject 0x317381 of `self` toward `other` in the same per-ray world.
bool MeleeNpc::canSee(MeleeObject self, MeleeObject other, RetailCombatPoint& point)
{
    // OG-595: the seated player's token stands for the car as an NPC's target (objectVehicle); the original's target is the
    // Vehicle there (NPC::_detect 0x2ff350, PlayerTest::getVehicle), whose own body and driver never hide it. The car hid the
    // player who got in, and every NPC lost them.
    if (other == playerObject() && playerVehicle() && !cityOg560NoCarArrest()) other = playerVehicle();
    return meleeRayWorld(*this, self, [&](RetailRaycastHost& host) {
        return retailLevelObjectCanSeeLevelObject(host, self, other, point);
    });
}

// GameObjectManager::getAttackableTarget 0x3160d9 (NPC::acquireTarget). OG-423: the ported
// retailGetAttackableTarget (world_host_npc_combat_binding.cpp) over the CityPlayback Characters as list 0: the fight
// opponents (name order), the payphone attacker, then the Player. The order decides only between equal integer
// distances (GameObjectManager's list order is not modelled: COMBAT.md OG-423).
MeleeObject MeleeNpc::attackableTarget(MeleeObject character)
{
    struct Targets final : RetailAttackableTargetWorld {
        MeleeNpc& n;
        std::vector<MeleeObject> objects;
        explicit Targets(MeleeNpc& npc) : n(npc)
        {
            auto& playback = n.playback;
            for (auto& [name, opponent] : playback.locoOpponents)
                if (meleeActorNamed(n.opening, name)) objects.push_back(meleeToken(opponent.melee));
            if (playback.payphonePursuer && playback.payphoneAttack) objects.push_back(meleeToken(playback.payphoneMelee));
            if (playback.player) objects.push_back(n.playerObject());
        }
        MeleeObject firstObject() override { return objects.empty() ? nullptr : objects.front(); }
        MeleeObject nextObject(MeleeObject object) override
        {
            const auto at = std::find(objects.begin(), objects.end(), object);
            return at == objects.end() || at + 1 == objects.end() ? nullptr : *(at + 1);
        }
        std::int32_t category(MeleeObject object) override { return n.objectCategory(object); }
        std::uint32_t flags4(MeleeObject object) override
        {
            // LevelObject +4: the record's word with bit 0 (isEnabled 0x31683d) for an enabled NPC and bit 2 for a
            // tagged one (NPC::tagForKill). The Player's word is not read on these paths (category 8).
            const auto b = n.need(object);
            if (b.player) return 1u;
            const bool enabled = !b.opponent || !b.opponent->disabled;
            return (n.objectFlags4(object) & ~1u) | (enabled ? 1u : 0u);
        }
        bool isDead(MeleeObject object) override { return n.objectIsDead(object); }
        std::int32_t health(MeleeObject object) override { return n.objectHealth(object); }
        RetailCombatPoint position(MeleeObject object) override { return n.objectPosition(object); }
        std::optional<std::int32_t> faction(MeleeObject object) override
        {
            if (n.need(object).player) return std::nullopt;
            return n.objectFaction(object);
        }
        std::uint32_t flags356(MeleeObject object) override { return n.need(object).melee->flags356; }
        MeleeObject target260(MeleeObject object) override { return n.tokenOf(n.need(object).melee->target); }
        std::int32_t weaponRange(MeleeObject object) override { return self(object).range(); }
        std::int32_t weaponType(MeleeObject object) override { return self(object).weaponType(); }
        MeleeObject player() override { return n.playerObject(); }
        const RetailFactions& factions() override { return n.factions(); }
        bool isVisibleOnScreen(MeleeObject) override
        {
            meleeUnported("LevelObject::isVisibleOnScreen 0x31696d (the Player's getAttackableTarget)");
        }

    private:
        RetailCombatWeapon& self(MeleeObject object)
        {
            if (object != n.combatSelf()) meleeUnported("getWeapon of another Character in getAttackableTarget");
            return n.weapon();
        }
    } targets{*this};
    return retailGetAttackableTarget(targets, character);
}

// OG-447: one list-0 object PlayerTest::getAttackableTarget 0x303315 walks for the player's lock: a CityPlayback
// Character (an enabled fight opponent, the payphone attacker) or the Player, the asker (s_type 8). The words are the
// ones MeleeNpc's GameObjectManager::getAttackableTarget world reads, taken when the lock is asked for.
struct CityLockObject {
    std::string name;
    bool player = false;               // s_type 8; every other object is an NPC (s_type 5)
    RetailCombatPoint position{};      // vt+0x30 GetPosition
    RetailCombatPoint front{};         // vt+0x3c GetFront (read on the asker only)
    uint32_t flags4 = 0;               // LevelObject +4: bit 0 enabled, bit 2 the record's or NPC::tagForKill's
    int32_t health = 0;                // vt+0x50 (vt+0x54 isDead: <= 0)
    bool dying = false;                // Character::isDying 0x2f15a1: animation 86 or 175
    int32_t category428 = 0;           // NPC +428
    std::optional<int32_t> faction;    // NPC +424
    uint32_t flags356 = 0;             // NPC +356
    std::optional<std::string> target; // Character +260
    MeleeBody body;                    // Character::getSkinMesh's skinned node (isVisibleOnScreen)
};

// The worlds the ported PlayerTest::getAttackableTarget (retailPlayerGetAttackableTarget, world_host_player_attack.cpp)
// reads, over CityLockObjects: the K19 list (RetailAttackableTargetWorld), the K18 s_type read
// (RetailCharacterCombatHost) and the attack world's isDying / GetFront / NPC +428 (RetailPlayerAttackWorld). Every
// other callee is not on that function's path and throws.
class CityPlayerLockWorld final : public RetailAttackableTargetWorld,
                                  public RetailCharacterCombatHost,
                                  public RetailPlayerAttackWorld {
public:
    CityPlayerLockWorld(std::vector<CityLockObject>& objects, const RetailFactions& factions,
                        const RetailVisibilityFrustum* frustum)
        : objects(objects), table(factions), frustum(frustum)
    {
    }
    RetailCombatObject token(size_t index) { return reinterpret_cast<RetailCombatObject>(&objects.at(index)); }
    CityLockObject& object(RetailCombatObject token)
    {
        for (auto& entry : objects)
            if (reinterpret_cast<RetailCombatObject>(&entry) == token) return entry;
        throw std::logic_error("PlayerTest::getAttackableTarget: a LevelObject that is no CityPlayback Character.");
    }
    RetailCombatObject named(const std::optional<std::string>& name)
    {
        if (!name) return nullptr;
        for (auto& entry : objects)
            if ((entry.player ? std::string("Player") : entry.name) == *name) return reinterpret_cast<RetailCombatObject>(&entry);
        return nullptr; // a disabled Character (list 2) or one this lock does not hold
    }
    RetailCombatObject playerToken()
    {
        for (size_t i = 0; i < objects.size(); ++i)
            if (objects[i].player) return token(i);
        return nullptr;
    }

    // ---- RetailAttackableTargetWorld (GameObjectManager::s_gom list 0, in CityLockObject order)
    RetailCombatObject firstObject() override { return objects.empty() ? nullptr : token(0); }
    RetailCombatObject nextObject(RetailCombatObject current) override
    {
        for (size_t i = 0; i + 1 < objects.size(); ++i)
            if (token(i) == current) return token(i + 1);
        return nullptr;
    }
    std::int32_t category(RetailCombatObject o) override { return object(o).player ? 8 : 5; }
    std::uint32_t flags4(RetailCombatObject o) override { return object(o).flags4; }
    bool isDead(RetailCombatObject o) override { return object(o).health <= 0; }
    std::int32_t health(RetailCombatObject o) override { return object(o).health; }
    RetailCombatPoint position(RetailCombatObject o) override { return object(o).position; }
    std::optional<std::int32_t> faction(RetailCombatObject o) override
    {
        if (object(o).player) meleeUnported("NPC +424 of the Player");
        return object(o).faction;
    }
    std::uint32_t flags356(RetailCombatObject o) override { return object(o).flags356; }
    RetailCombatObject target260(RetailCombatObject o) override { return named(object(o).target); }
    std::int32_t weaponRange(RetailCombatObject) override { meleeUnported("getWeapon ->getRange (K19, the player lock)"); }
    std::int32_t weaponType(RetailCombatObject) override { meleeUnported("getWeapon ->getWeaponType (K19, the player lock)"); }
    RetailCombatObject player() override { return playerToken(); }
    const RetailFactions& factions() override { return table; }
    bool isVisibleOnScreen(RetailCombatObject o) override
    {
        // LevelObject::isVisibleOnScreen 0x31696d: getSkinMesh NULL -> false; else CameraManager's
        // getCamera()->getViewFrustum() (read first), then the mesh's getTransformedBoundingBox, and
        // SViewFrustum::intersects 0x2178cd (retailBatchFrustumIntersects, as retailLevelObjectIsVisibleOnScreen).
        auto& entry = object(o);
        if (!entry.body.actor || entry.body.actor->skins.empty()) return false;
        if (!frustum)
            throw std::logic_error("LevelObject::isVisibleOnScreen 0x31696d: CityPlayback has no camera view frustum "
                                   "(CityPlayback::viewFrustum, bound by the renderer).");
        return retailBatchFrustumIntersects(*frustum, meleeSkinBox(entry.body));
    }

    // ---- RetailCharacterCombatHost (only s_type is on getAttackableTarget's path: 0x303374)
    std::int32_t combatRand48() override { meleeUnported("lrand48 (the player lock)"); }
    void combatPlaySound(std::int32_t) override { meleeUnported("SoundManager::playEx (the player lock)"); }
    std::uint32_t combatRealTime() override { meleeUnported("getRealTime (the player lock)"); }
    std::int32_t objectCategory(RetailCombatObject o) override { return category(o); }
    RetailCombatPoint objectPosition(RetailCombatObject o) override { return position(o); }
    std::int32_t objectAnimation(RetailCombatObject) override { meleeUnported("Character +124 (the player lock)"); }
    bool objectIsDead(RetailCombatObject o) override { return isDead(o); }
    std::uint32_t objectFlags4(RetailCombatObject o) override { return flags4(o); }
    std::int32_t objectFaction(RetailCombatObject) override { meleeUnported("NPC +424 (K18, the player lock)"); }
    void objectPunched(RetailCombatObject, std::int32_t, std::int32_t, RetailCombatObject) override
    {
        meleeUnported("Character::punched (the player lock)");
    }
    void objectApplyDamage(RetailCombatObject, std::int32_t, RetailCombatObject, bool) override
    {
        meleeUnported("applyDamage (the player lock)");
    }
    void objectShooted(RetailCombatObject, std::int32_t, RetailCombatObject) override
    {
        meleeUnported("shooted (the player lock)");
    }
    bool castRay(RetailCombatObject, const RetailCombatPoint&, const RetailCombatPoint&, RetailCombatPoint&,
                 RetailCombatPoint&, RetailCombatObject&) override
    {
        meleeUnported("LevelObject::CastRay (K18, the player lock)");
    }
    RetailCombatObject playerObject() override { return playerToken(); }
    RetailCombatObject playerVehicle() override { meleeUnported("PlayerTest::getVehicle (the player lock)"); }
    std::int32_t playerUnknown372() override { meleeUnported("PlayerTest +372 (the player lock)"); }
    std::uint32_t playerFlags240() override { meleeUnported("PlayerTest +240 (the player lock)"); }
    void playerClearHitByCar() override { meleeUnported("PlayerTest hit-by-car clear (the player lock)"); }
    RetailCombatPoint cameraPosition() override { meleeUnported("CameraManager::getPosition (the player lock)"); }
    RetailCombatPoint cameraLookAt() override { meleeUnported("CameraManager::getLookAt (the player lock)"); }
    void hitWarning(std::int32_t) override { meleeUnported("CHudManager hit warning (the player lock)"); }
    void controlUnlock() override { meleeUnported("ControlManager::unlock (the player lock)"); }
    void addNpcAi(RetailCombatObject, std::int32_t) override { meleeUnported("AIManager::addAI (the player lock)"); }
    void addVehicleAi(RetailCombatObject, std::int32_t) override { meleeUnported("AIManager::addAI (the player lock)"); }
    void raiseNpcEvent(std::int32_t, RetailCombatObject) override { meleeUnported("EvNPC (the player lock)"); }
    void raiseNpcDespawn(RetailCombatObject) override { meleeUnported("EvNPCDespawn (the player lock)"); }
    void* grabBloodSplash(std::int32_t) override { meleeUnported("SceneNodeManager::grab (the player lock)"); }
    void setMaterialFlag(void*, std::uint32_t, bool) override { meleeUnported("SetMaterialFlag (the player lock)"); }
    void addToRoot(void*) override { meleeUnported("addChild (the player lock)"); }
    void setNodeVisible(void*, bool) override { meleeUnported("setVisible (the player lock)"); }
    void setNodePosition(void*, const RetailCombatPoint&) override { meleeUnported("setPosition (the player lock)"); }
    void updateNodeAbsolutePosition(void*, bool) override { meleeUnported("updateAbsolutePosition (the player lock)"); }
    bool restartBloodSplashTimeline(void*) override { meleeUnported("blood splash timeline (the player lock)"); }

    // ---- RetailPlayerAttackWorld (isDying, NPC +428, GetFront are on getAttackableTarget's path)
    RetailAttackableTargetWorld& targets() override { return *this; }
    bool isDying(RetailCombatObject o) override { return object(o).dying; }
    std::int32_t npcCategory428(RetailCombatObject o) override
    {
        if (object(o).player) meleeUnported("NPC +428 of the Player");
        return object(o).category428;
    }
    RetailCombatPoint front(RetailCombatObject o) override { return object(o).front; }
    bool isDown(RetailCombatObject) override { meleeUnported("Character::isDown (the player lock)"); }
    void photographed(RetailCombatObject) override { meleeUnported("photographed (the player lock)"); }
    bool isEnabled(RetailCombatObject o) override { return (flags4(o) & 1u) != 0; }
    bool canSeeLevelObject(RetailCombatObject, RetailCombatObject, RetailCombatPoint&) override
    {
        meleeUnported("LevelObject::canSeeLevelObject (the player lock)");
    }
    bool castRay(RetailCombatObject, const RetailCombatPoint&, const RetailCombatPoint&, RetailCombatPoint&,
                 RetailCombatPoint&, RetailCombatObject&, bool) override
    {
        meleeUnported("LevelObject::CastRay (the player lock)");
    }
    std::int32_t cameraMode() override { meleeUnported("CameraManager +0x10 (the player lock)"); }
    std::int32_t cameraFov() override { meleeUnported("CameraManager::getFOV (the player lock)"); }
    void hudMessage(std::int32_t, std::int32_t, std::int32_t) override { meleeUnported("Message::setMessage (the player lock)"); }
    void onObjectKilled(RetailCombatObject) override { meleeUnported("PlayerTest::onObjectKilled (the player lock)"); }
    RetailCombatObject lockTarget() override { meleeUnported("Lock::getInstance ->target (the player lock)"); }
    void lockSetTarget(RetailCombatObject) override { meleeUnported("Lock::setTarget (the player lock)"); }
    void raisePlayerEvent(std::int32_t) override { meleeUnported("EvPlayer (the player lock)"); }
    RetailWeaponState* currentWeapon() override { meleeUnported("WeaponManager::getCurrentWeapon (the player lock)"); }
    std::int32_t ammo(std::int32_t) override { meleeUnported("WeaponManager::getAmmo (the player lock)"); }
    RetailWeaponAmmo& ammoStore() override { meleeUnported("the WeaponManager ammo store (the player lock)"); }
    RetailWeaponState* characterWeapon(RetailCombatObject) override { meleeUnported("getWeapon (the player lock)"); }
    std::int32_t characterAccuracy(RetailCombatObject) override { meleeUnported("Character +252 (the player lock)"); }
    RetailCombatObject vehicleDriver(RetailCombatObject) override { meleeUnported("Vehicle +0x2b8 (the player lock)"); }

private:
    std::vector<CityLockObject>& objects;
    const RetailFactions& table;
    const RetailVisibilityFrustum* frustum;
};

class MeleeSfxNpc final : public RetailAiCombatNpc {
public:
    explicit MeleeSfxNpc(CityMeleeState& melee) : melee(&melee) {}
    std::uint32_t combatFlags356() override { return melee->flags356; }
    void setCombatAttackState452(bool value) override { melee->attackState452 = value; }

private:
    CityMeleeState* melee;
};

class MeleeSfxHost final : public RetailAiCombatSfxHost {
public:
    explicit MeleeSfxHost(MeleeNpc& npc) : npc(npc) {}
    std::uint32_t realTime() override { return npc.combatRealTime(); }
    std::int32_t sfxRand48() override { return npc.combatRand48(); }
    void playSound(std::int32_t id) override { npc.combatPlaySound(id); }
    std::vector<RetailAiCombatNpc*> category5Objects() override
    {
        objects.clear();
        auto& playback = npc.playback;
        if (playback.payphonePursuer && playback.payphoneAttack) objects.emplace_back(playback.payphoneMelee);
        for (auto& [name, opponent] : playback.locoOpponents)
            if (!opponent.disabled) objects.emplace_back(opponent.melee);
        // OG-524: the SpawnPoint pedestrians are s_type-5 objects too (an attacking cop's or gang member's +356 0x40 takes
        // the +452 store; the loop's order changes nothing).
        if (auto* bodies = playback.characterBodies.get())
            for (auto& [slot, e] : bodies->pedestrians)
                if (auto b = cityPedestrianMeleeBody(playback, *e)) objects.emplace_back(*b->melee);
        std::vector<RetailAiCombatNpc*> result;
        for (auto& object : objects) result.push_back(&object);
        return result;
    }

private:
    MeleeNpc& npc;
    std::vector<MeleeSfxNpc> objects;
};

// NPC::_detect 0x2ff181 (retailNpcDetect) of a fight NPC: its target in sight within the search radius raises EvNPC
// 18, a lost one EvNPC 19 (to the AIManager controllers).
void meleeDetect(MeleeNpc& npc)
{
    struct Detect final : RetailAiDetectNpc, RetailAiDetectHost {
        MeleeNpc& n;
        explicit Detect(MeleeNpc& value) : n(value) {}
        std::uint32_t& detectFlags356() override { return n.self.melee->flags356; }
        RetailAiObject detectTarget() override { return n.combatTarget(); }
        void storeDetectTarget(RetailAiObject object) override { n.npcStoreTarget(object); }
        bool hasSceneNode() override { return true; } // every fight body has its scene
        float searchRadiusSquared() override { return static_cast<float>(n.record().fields[9]); } // NPC +388
        std::int32_t detectCategory428() override { return n.record().fields[0]; }
        RetailAiPoint detectPosition() override { return n.combatPosition(); }
        RetailAiPoint front() override { return n.combatFront(); }
        bool detectCanSee(RetailAiObject object, RetailAiPoint& point) override
        {
            return n.canSee(n.combatSelf(), object, point);
        }
        // OG-532: NPC::_arrest 0x2fd6c1 (bl at 0x2ff51e): RetailNpcCombat's retailNpcArrest over this MeleeNpc.
        void arrest() override
        {
            ++n.playback.npcArrestCalls;
            retailNpcArrest(n.context());
        }
        void raiseDetectEvent(std::int32_t state) override { n.raiseNpcEvent(state, n.combatSelf()); }
        // ScriptManager::isInCinematic 0x33d04d. OG-482: the fight NPCs take their NPC::Update in cinematic frames too
        // (OG-480), so _detect's +356 0x800000 follows the frame's cinematic.
        bool inCinematic() override { return n.playback.inCinematic; }
        bool objectHasSceneNode(RetailAiObject) override { return true; }
        std::int32_t objectCategory(RetailAiObject object) override { return n.objectCategory(object); }
        std::uint32_t objectMovementFlags(RetailAiObject object) override { return n.objectMovementFlags(object); }
        RetailAiObject objectVehicle(RetailAiObject object) override { return n.objectVehicle(object); }
        RetailAiPoint objectPosition(RetailAiObject object) override { return n.objectPosition(object); }
        RetailAiObject detectPlayer() override { return n.playerObject(); }
        // PlayerTest +240 is the Player's Character +236 movement word (RetailWorldAiDetect; ldr [GetPlayer(), #0xf0] at
        // 0x2ff514). OG-532: the CityPlayback player's word is the seat bit 0x400 (objectMovementFlags) and the player's
        // Character clock word (CityPlayback::playerCombat), whose bit 31 Character::setAnimation 0x2f1d91 sets for the
        // 164 get-up (selectRetailAnimation) and switchCombatAnimation's 164 end clears. Only the arrest test reads it.
        // OPENGANGSTAR_OG532_NO_ARREST=1 (review diagnostic) gives the seat bit alone, as before OG-532.
        std::uint32_t detectPlayerFlags240() override
        {
            const auto player = n.playerObject();
            if (!player) return 0u;
            if (cityOg532NoArrest()) return n.objectMovementFlags(player);
            return n.objectMovementFlags(player) | n.playback.playerCombat.movementFlags;
        }
    } detect{npc};
    retailNpcDetect(detect, detect);
}

// OG-696: a CityRender NPC as the host of Character::updateAnimation 0x2f3489's one body (retailCharacterUpdateAnimation,
// as the player's CityPlayerAnimationHost): its clock steps, the Bip01-node's track is sampled, and with +149 the root's
// displacement in this frame becomes the body's velocity, for every clip (the runs, a car hit's fall 17..21, the exit and
// thrown-out clips), which the world frame integrates (OG-485). The skeleton's root at (0, 0, +156) is
// cityNpcClipSkeleton's.
// Deviations: a step that would leave CityRender's ground or cross a wall has no velocity (crossesWall); an NPC without a
// body (no vehicle world) has its pose moved here. `moves` false: the SpawnPoint stand-in walk owns the pose and is drawn
// instead of the clock's clip (cityPedestrianClip), so the clip moves nothing.
class CityNpcAnimationHost final : public RetailCharacterAnimationHost {
public:
    CityNpcAnimationHost(const MeleeBody& self, const CityTerrain& terrain, CityCharacterBody* body, int32_t elapsed, bool moves)
        : self(self), terrain(terrain), body(body), elapsed(elapsed), moves(moves)
    {
    }
    RetailAnimationClock& animationClock() override { return self.melee->clock; }
    bool animationRootBound() override { return true; } // NPC::Load's bindAnimation("Bip01")
    const CityAnimationChannel& animationRootChannel(std::int32_t animation) override
    {
        const auto& clip = self.actor->combatClips.at(animation);
        for (const auto& channel : clip.channels)
            if (channel.transform == CityAnimationTransform::translation && channel.target == "Bip01-node") return channel;
        // The library has no track of the root: it stands where the last setPosition left it.
        standing.transform = CityAnimationTransform::translation;
        standing.target = "Bip01-node";
        standing.clipStartMs = self.melee->clock.startMs;
        standing.keys = CityAnimationKeys{{0, {0, 0, 0, 0}}};
        return standing;
    }
    RetailAnimationPoseEvaluator* animationPose() override { return nullptr; }
    bool animationBodyPresent() override { return moves; }
    std::array<float, 16> animationAbsoluteTransformation() override
    {
        return sceneMatrix(actorTransform(*self.actor, self.pose));
    }
    std::array<float, 2> animationStoredDirection() override
    {
        meleeUnported("Character::updateAnimation 0x2f374c's stored direction (+150) of an NPC");
    }
    void wakeAnimationBody() override {} // setRootVelocity wakes the body
    void setAnimationBodyVelocity(float x, float y) override
    {
        auto& pose = *self.pose;
        const float seconds = float(elapsed) * 0.001f;
        auto next = add(pose.position, {x * 100.f * seconds, y * 100.f * seconds, 0});
        next[2] = pose.groundZ();
        const auto ground = terrain.groundContact(next, pose.groundTriangle);
        if (ground) next[2] = pose.stepZ(ground->height);
        const bool free = ground && !crossesWall(terrain, pose.position, next, 28);
        if (body) {
            body->setRootVelocity(free ? x : 0.f, free ? y : 0.f);
        } else if (free) {
            pose.position = next;
            pose.groundTriangle = ground->triangle;
        }
    }
    void setAnimationRootHeight(float z) override { self.melee->rootHeight156 = z; }
    void setAnimationRootPosition(const std::array<float, 3>& position) override { self.melee->rootPosition = position; }

private:
    const MeleeBody& self;
    const CityTerrain& terrain;
    CityCharacterBody* body;
    int32_t elapsed;
    bool moves;
    CityAnimationChannel standing{};
};

// Character::updateAnimation 0x2f3489 of a CityRender NPC (0x2fff0c). Returns whether the clip reached its last frame.
bool cityNpcUpdateAnimation(const MeleeBody& self, const CityTerrain& terrain, CityCharacterBody* body, int32_t elapsed,
                            bool moves)
{
    CityNpcAnimationHost host(self, terrain, body && body->alive() ? body : nullptr, elapsed, moves);
    return retailCharacterUpdateAnimation(host, float(elapsed));
}

// OG-439: NPC::Update's movement branch (0x300504; a walkToLocation / runToLocation in progress: +356 & 3, GuardController
// states 10 and 1; OG-501: a pedestrian's NPC::flee): Character::turnToward(the adjusted destination), Character+149 = 1
// (the clip's root motion), and the arrival when the squared XY distance to the destination is below the setDestination
// limit squared (fcmplt at 0x300558): +356 &= ~3, NPC::Stop (vt+0x70) unless +356 has 0x400000, then +356 |= 0x4000,
// EvNPC 1 (0x300874; GuardController 10 -> 2 and 1 -> 3; CivPassiveController has no row for it in state 5) and
// Character::startTurn(8) (0x30087c). Returns whether it arrived.
// Deviation: NPC::Update step 4's CheckDestination (LevelObject::canGoToPoint's Box2D ray) is not run, so the adjusted
// destination is the destination (as step 4 sets it in a cinematic); the root motion still stops at walls
// (CityNpcAnimationHost's crossesWall). OG-595: on the way to a car door (+356 0x2800) it is run (cityNpcBeforeUpdate): the
// car itself may stand between the NPC and the door.
bool cityNpcMovementBranch(MeleeNpc& npc, const MeleeBody& self)
{
    auto& melee = *self.melee;
    const auto& pose = *self.pose;
    npc.npcTurnToward((melee.flags356 & 0x2800u) ? melee.adjustedDestination.value_or(melee.destination) : melee.destination);
    melee.clock.rootMotion = true;
    const float dx = melee.destination[0] - pose.position[0], dy = melee.destination[1] - pose.position[1];
    if (!(dx * dx + dy * dy < static_cast<float>(melee.destinationLimitSquared))) return false;
    melee.flags356 &= ~3u;
    if (!(melee.flags356 & 0x400000u)) npc.npcStop();
    // 0x300570: +356 0x800 / 0x2000, the arrival at a car door (OG-595: Character::enterVehicle 0x2f50c9), has neither the
    // 0x4000 nor the EvNPC 1.
    if (cityNpcArriveAtVehicle(npc)) return false;
    melee.flags356 |= 0x4000u;
    npc.raiseNpcEvent(1, npc.combatSelf());
    // Character::startTurn 0x2f1781 turns only toward a non-zero Character +272 direction, which only
    // Character::setTurnDirection 0x2f2119 (a script's; CityPlayback binds it for the Player only, OG-646) writes; a fight
    // NPC's and a pedestrian's stay zero, so the call changes nothing.
    return true;
}

// One NPC::Update of a melee NPC (the subset above): _detect (OG-423), the isDown get-up, the animation step and
// NPC::switchAnim, the run root motion, then the attack branch.
void updateMeleeNpc(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain, MeleeBody self,
                    int32_t elapsed)
{
    MeleeNpc npc(playback, opening, terrain, self);
    auto& melee = *self.melee;
    auto& pose = *self.pose;
    const auto cc = npc.context().characterContext();
    cityNpcBeforeUpdate(npc); // OG-595: 0x2ffe34 (the seated target left his car) and CheckDestination
    // Character::isDown 0x2f1581: -1 or 162. A never-animated NPC (-1 before any selection) is idle, not down.
    const auto isDown = [&] {
        return (melee.clock.animation == -1 && melee.lastAnimation != -1) || melee.clock.animation == 162;
    };
    // OG-482: NPC::Update 0x2ffe84 (before step 3): in a cinematic (isInCinematic 0x33d04d) an NPC without a controller
    // (+0x1c, the controller AIManager::addAI gave it: fightAiState) whose +428 is not 3 (0x300478) and whose +356 has
    // 0x40 (an attack: 0x30048c) clears that 0x40 (0x300492) and raises EvNPC 0xd (EventManager::raise 0x35494c, the
    // event's state 0xd at 0x3004b8) through the application's EventManager (Application +0x38: the session's AIManager
    // one, raiseNpcEvent). Step 4's cinematic branch (0x2ffea4: without +356 0x2800 the adjusted destination is the
    // destination, no CheckDestination) is this port's CheckDestination in every frame (the movement branch below).
    if (playback.inCinematic && !playback.fightAiState(self.name) && npc.record().fields[0] != 3 &&
        (melee.flags356 & 0x40u)) {
        melee.flags356 &= ~0x40u;
        npc.raiseNpcEvent(0xd, npc.combatSelf());
    }
    // OG-439: NPC::Update step 3 (0x2ffe94, NPC.md): NPC::isOutsideSearchRadius 0x2fd565 (+428 5 only: the NPC more
    // than sqrt(+388) from its +360 search origin) with a typed weapon (vt+0xd8 getWeapon, getWeaponType != 0) whose
    // Character::isTargetInRange 0x2f3d41 (float(getRange() * 2), float(getCone())) fails raises EvNPC 26 (0x3003e4).
    // The only raiser of 26 (scripts/evnpc_raisers.py); GuardController takes it from state 8 to 2.
    if (npc.npcIsOutsideSearchRadius()) {
        auto& current = npc.weapon();
        if (current.weaponType() != 0 &&
            !retailCharacterIsTargetInRange(cc, static_cast<float>(current.range() * 2),
                                            static_cast<float>(current.cone())))
            npc.raiseNpcEvent(26, npc.combatSelf());
    }
    // OG-423: NPC::Update step 6 (NPC.md): alive, NPC::_detect when +356 has 0x80 (GuardController state 3).
    if (*self.health > 0 && (melee.flags356 & 0x80u)) meleeDetect(npc);
    // 0x2fff04: down with health: 164 (get up) once +448 passes 2999 ms. OG-487: NPC::Update's down part whole
    // (cityNpcDownUpdate, the pedestrians'): a car hit's +196 car keeps the get-up back while the NPC is under it, and
    // its isUnderCar damage is NPC::applyDamage of the car (the +4 bit 2 test, NPC::notifyAttacked).
    if (isDown() && *self.health > 0)
        cityNpcDownUpdate(self, cityCharacterBodyOf(playback, self), pose.position, elapsed, npc.record().fields[6],
                          [&](std::int32_t damage, RetailVehicle& car) {
                              if (meleeNpcApplyDamage(self, damage)) meleeNotifyAttackedByCar(npc, car);
                          });
    // OG-485: NPC::UpdateSceneNode 0x2fffce (0x30042a when down): the pose is the body's, integrated by the last world
    // frame; alive, the body's velocity was zeroed before Character::updateAnimation (0x2ffef4..0x2ffefc).
    auto* characterBody = cityNpcBodyUpdate(playback, self);
    // 0x2fff0c: Character::updateAnimation, then NPC::switchAnim on the clip's last frame.
    if (melee.clock.animation != -1) {
        const bool last = cityNpcUpdateAnimation(self, terrain, characterBody, elapsed, true);
        if (last) {
            retailCharacterSwitchAnimation(cc);
            const auto a = melee.clock.animation;
            if (a == 83 || a == 84 || a == 85) {
                if (melee.flags356 & 0x40u) retailCharacterGoToCombatIdle(cc);
                else if (melee.flags356 & 4u)
                    npc.combatSetAnimation(npc.combatSpecificAnimation(165), 1.f, true, false, false);
            } else if (a == 96) {
                npc.combatSetAnimation(npc.combatSpecificAnimation(165), 1.f, true, false, false);
            }
        }
    }
    const auto run = npc.combatSpecificAnimation(188), walk = npc.combatSpecificAnimation(202);
    pose.walking = melee.clock.animation == run || melee.clock.animation == walk;
    pose.clipTimeMs += elapsed;
    if (isDown()) { // 0x2fff40 / 0x300428: +196 set: +448 = 0 (OG-487: a car hit's, as a pedestrian's)
        if (characterBody && characterBody->hitByVehicle()) melee.downMs = 0;
        return;
    }
    if (*self.health > 0) cityNpcReapproachVehicle(npc); // OG-595: 0x300178 (+356 0x800 / 0x2000)
    // 0x300206: without +356 0x400, the attack branch, else the movement, wait and frozen branches.
    if (melee.flags356 & 0x400u) return;
    if ((melee.flags356 & 0x840u) == 0x40u && !(melee.movementFlags & 0x30000u) && !(melee.flags356 & 0x2000u)) {
        if (!melee.attackState452 && !isDown()) {
            RetailAiGlobals globals{playback.combatSfxTimer};
            MeleeSfxHost sfx(npc);
            retailNpcTriggerCombatSFX(globals, sfx, npc.record().fields[3]);
            playback.combatSfxTimer = globals.combatSfxTimer;
        }
        retailNpcAttackCurrentTarget(npc.context());
    } else if (melee.flags356 & 3u) {
        cityNpcMovementBranch(npc, self);
    } else if (melee.flags356 & 8u) {
        // OG-439: the wait branch (0x30022a, NPC::wait's 8: GuardController state 2): the body's velocity zeroed
        // (OG-485: 0x30023c, the body's), +352 += elapsed, and once +352 / 1000 (__aeabi_idiv) exceeds the
        // +348 seconds, EvNPC 5 (0x300280; GuardController 2 -> 1) and +356 &= ~8.
        if (characterBody) characterBody->setLinearVelocity(0.0f, 0.0f);
        melee.waitElapsed += elapsed;
        if (melee.waitElapsed / 1000 > melee.waitDuration) {
            npc.raiseNpcEvent(5, npc.combatSelf());
            melee.flags356 &= ~8u;
        }
    }
    // +356 0x10 (NPC::freeze) zeroes the body's velocity only; freeze is unported for the fight NPCs (CityFightAi).
}

// NPC::attackTarget(LevelObject*) 0x2fe339 on a body: the named Character ("Player" the player), or NULL
// (acquireTarget) without a name.
void meleeAttackTarget(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain, MeleeBody self,
                       const std::optional<std::string>& target)
{
    MeleeNpc npc(playback, opening, terrain, self);
    retailNpcAttackTarget(npc, npc.tokenOf(target));
}

// The player's clock: its punched reactions, (OG-453) its Character::punch / kick clips and combat idle 89 and
// (OG-457) 96, goFromCombatToIdle's way back to the idle. At a clip's last frame PlayerTest::updateAnim calls
// PlayerTest::switchAnim 0x303bb9:
// * a deferred animation (PlayerTest +0xf8, Character::setNextAnimation: a request Character::setAnimation 0x2f1d91
//   deferred over 86 / 164) goes first: setAnimation(next, 1.0f, true, true, false), next = -1 (0x303bce..0x303bec);
// * else Character::switchCombatAnimation 0x2f517d (retailCharacterSwitchCombatAnimation): 90..95 / 144 select 89
//   (+240 &= ~0x10000000, |= 0x20000000), 83..85 the player's goToCombatIdle (89), 86 (and 175) move +240 0x2000 to
//   0x4000, then 86 / 87 / 88 / 162 / 175 clear the animation (-1), 164 selects the idle 165 (+240 &= ~0x80000000,
//   the hit-by-car clear and CControlManager::unlock), 96 the idle 165; any other clip (89's loop) clears
//   +0x10000000 and returns false, and PlayerTest::switchAnim's own cases (cars, turns, the gun returns) follow, none
//   of which this clock holds.
// Then PlayerTest::Update 0x304ec9 (0x3053f6..0x305444, after updateAnim): isCurrentAnimation(-1) with health
// selects 164 (the get-up). On this clock -1 also stands for PlayerTest's idle 165, so only a clip switchCombatAnimation
// cleared is the original's -1.
// OG-504: whether PlayerTest::switchAnim 0x303bb9's jump table (0x303c0c, indices 0..0xd4) sends `animation` to a case of
// its own rather than to the common tail 0x303cac (build/reviews/OG-504/scripts/jumptable.py decodes the 213 words).
bool cityPlayerSwitchAnimOwnCase(int32_t animation)
{
    static constexpr std::array<int32_t, 37> ownCases{1,  2,  3,  4,  7,  8,  9,  10, 11,  12,  13,  14,  15,
                                                      16, 17, 18, 19, 20, 21, 22, 23, 26,  28,  30,  31,  32,
                                                      33, 54, 58, 63, 96, 190, 193, 198, 204, 207, 212};
    return std::find(ownCases.begin(), ownCases.end(), animation) != ownCases.end();
}

// OPENGANGSTAR_OG614_LEGACY_ROOT_MOTION=1 only (OG-614 replaced it with CityPlayerAnimationHost and the shared body):
// the OG-608 STAND-IN (partial) for Character::updateAnimation 0x2f3489's root motion of the jump-out clips 7 / 8 (+149 set,
// +150 clear: each frame the root node's position delta, rotated by the scene node's absolute transformation, divided by
// the frame time into the collision body's velocity, 0x2f3582..0x2f3658; the root then goes back to 0, 0, 0 with its Z
// kept in +156). The body's collisions are removed until the clip ends (PlayerTest::stopDriving's +260, reset by
// PlayerTest::Update 0x30558c after 7 / 8), so nothing stops it. CityRender moves the pose by the clip's whole Bip01-node
// displacement (its end minus its start, through the skeleton's parents and the pose's placement) times the cursor's
// progress this frame, the linear split animatedSkeleton's root removal draws with (removeRootMotion), on CityRender's
// ground (Z and triangle from the ground under the new point; no ground there: the pose stays, counted in the travel
// only when it moved). The per-frame sampled delta is not used: the drawn root plus the pose is the clip's root either
// way.
void cityPlayerJumpOutRootMotion(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain,
                                 float cursorBefore, float cursorAfter)
{
    auto& pose = *playback.player;
    const auto& actor = openingPlayer(opening);
    const auto found = actor.combatClips.find(playback.playerCombat.clock.animation);
    const auto root = std::find_if(actor.model.nodes.begin(), actor.model.nodes.end(),
                                   [](const CityNode& node) { return node.name == "Bip01-node"; });
    if (found == actor.combatClips.end() || !found->second.durationMs || root == actor.model.nodes.end())
        throw std::logic_error("OG-608: the jump-out clip's root motion without the Player's clip " +
                               std::to_string(playback.playerCombat.clock.animation) + " or its Bip01-node.");
    const auto& clip = found->second;
    const auto rootIndex = static_cast<size_t>(root - actor.model.nodes.begin());
    const double duration = clip.durationMs;
    const auto fraction = [&](float cursor) { return std::clamp(double(cursor) / duration, 0., 1.); };
    const double progress = fraction(cursorAfter) - fraction(cursorBefore);
    if (progress <= 0) return;
    const auto kept = animatedSkeleton(actor.model, clip, duration, false).at(rootIndex)[3];
    const auto removed = animatedSkeleton(actor.model, clip, duration, true).at(rootIndex)[3];
    const auto travel = direction(actorTransform(actor, &pose), add(kept, scale(removed, -1)));
    std::array<float, 3> next{pose.position[0] + float(travel[0] * progress), pose.position[1] + float(travel[1] * progress),
                              pose.groundZ()};
    const auto hit = terrain.groundContact(next, pose.groundTriangle);
    if (!hit) return;
    next[2] = hit->height;
    playback.jumpOutRootTravelCm += std::hypot(next[0] - pose.position[0], next[1] - pose.position[1]);
    pose.position = next;
    pose.groundTriangle = hit->triangle;
}

// OG-614: CityRender's player as the host of Character::updateAnimation 0x2f3489's one body
// (retailCharacterUpdateAnimation, port/retail_character.h; ARM in port/build/reviews/OG-614/arm/):
// * the clock (Character +0x7c..+0x9c) is CityPlayback::playerCombat.clock, the one Character clock CityRender keeps for
//   the player (its -1 also stands for PlayerTest's own idle 165, which updateAnim never reaches: 0x303ffa);
// * AnimationInfo +168 (0x2f349a) is the Player model's Bip01-node (PlayerTest::switchContext's bindAnimation("Bip01"));
// * the root channel is the Bip01-node translation track of the clip CityRender plays for the animation
//   (CityActor::combatClips: the whole library track with its clipStartMs, OG-379);
// * the animator +164 is not evaluated (animationPose NULL): the root track is sampled at the clock's absolute time
//   start + cursor % length. The animator's detached evaluation (0x2af422) would take that time modulo its period, the
//   library's length; every clip CityRender binds lies inside its library (CityAnimationSource start..end), so
//   start + cursor % length < end <= the period and the modulo never applies (pinned in tests/retail_player.cpp);
// * +180 collisionBody is PlayerTest +184, the player's CityCharacterBody while its world lives, with or without its
//   collisions (PlayerTest::stopDriving's +260 removes them for the jump-out clips 7 / 8, the body stays: the velocity is
//   still written then);
// * sceneNode vt+0x38 is the pose's placement (actorTransform), column-major as Irrlicht's CMatrix4;
// * +156 and the root's setPosition(0, 0, 0) (0x2f367a..0x2f368a) are playerCombat's rootHeight156 / rootPosition, which
//   the player's skeleton of a clip on its clock takes (cityPlayerClockSkeleton).
class CityPlayerAnimationHost final : public RetailCharacterAnimationHost {
public:
    CityPlayerAnimationHost(CityPlayback& p, const CityOpening& opening) : playback(p), actor(openingPlayer(opening))
    {
        const auto root = std::find_if(actor.model.nodes.begin(), actor.model.nodes.end(),
                                       [](const CityNode& node) { return node.name == "Bip01-node"; });
        if (root != actor.model.nodes.end()) rootNode = static_cast<size_t>(root - actor.model.nodes.begin());
    }
    RetailAnimationClock& animationClock() override { return playback.playerCombat.clock; }
    bool animationRootBound() override { return rootNode.has_value(); }
    const CityAnimationChannel& animationRootChannel(std::int32_t animation) override
    {
        const auto clip = actor.combatClips.find(animation);
        if (clip != actor.combatClips.end())
            for (const auto& channel : clip->second.channels)
                if (channel.transform == CityAnimationTransform::translation &&
                    (channel.node ? *channel.node == *rootNode : channel.target == "Bip01-node"))
                    return channel;
        // A clip keeps every library track of the model (readClipIndexed, OG-379), so no Bip01-node track means the
        // library has none: the animator's evaluation leaves the node, and vt+0xb0 reads its translation as it stands
        // (the previous setPosition, 0x2f367a..0x2f368a; the model's bind translation before the first). An animation
        // with no clip at all never reaches this clock through Character::setAnimation (meleeSetAnimation refuses it);
        // only a clock set by hand (unit fixtures) holds one, and it has no track either.
        const auto standing = playback.playerCombat.rootPosition
            ? *playback.playerCombat.rootPosition
            : std::array<float, 3>{actor.model.nodes[*rootNode].translation[0], actor.model.nodes[*rootNode].translation[1],
                                   actor.model.nodes[*rootNode].translation[2]};
        untracked.node = rootNode;
        untracked.transform = CityAnimationTransform::translation;
        untracked.target = "Bip01-node";
        untracked.clipStartMs = playback.playerCombat.clock.startMs;
        untracked.keys = CityAnimationKeys{{0, {standing[0], standing[1], standing[2], 0}}};
        return untracked;
    }
    RetailAnimationPoseEvaluator* animationPose() override { return nullptr; }
    bool animationBodyPresent() override { return body() != nullptr; }
    std::array<float, 16> animationAbsoluteTransformation() override
    {
        // sceneNode (+16) vt+0x38: m[4 * column + row]; m0 / m4 / m8 are the world X of the node's X, Y and Z axes.
        const auto placement = actorTransform(actor, &*playback.player);
        std::array<float, 16> m{};
        for (size_t column = 0; column < 3; ++column)
            for (size_t row = 0; row < 3; ++row) m[4 * column + row] = placement[column][row];
        for (size_t row = 0; row < 3; ++row) m[12 + row] = placement[3][row];
        m[15] = 1;
        return m;
    }
    // OG-618: Character +0x38 / +0x3c (PlayerTest +0x3c / +0x40), the stored direction the +150 branch reads
    // (0x2f3784 / 0x2f378c): CityPlayback::playerFacing, which ResetPlayerTest, orientTowards and the car exit store.
    std::array<float, 2> animationStoredDirection() override
    {
        return {playback.playerFacing[0], playback.playerFacing[1]};
    }
    void wakeAnimationBody() override { body()->wakeUp(); }
    void setAnimationBodyVelocity(float x, float y) override { body()->setLinearVelocity(x, y); }
    void setAnimationRootHeight(float z) override { playback.playerCombat.rootHeight156 = z; }
    void setAnimationRootPosition(const std::array<float, 3>& position) override
    {
        playback.playerCombat.rootPosition = position;
    }

private:
    CityCharacterBody* body() const
    {
        auto* bodies = playback.characterBodies.get();
        auto* e = bodies && bodies->player ? bodies->player->body.get() : nullptr;
        return e && e->alive() ? e : nullptr;
    }
    CityPlayback& playback;
    const CityActor& actor;
    std::optional<size_t> rootNode;
    CityAnimationChannel untracked{}; // the root a library without a Bip01-node track leaves standing
};

// OG-614: the root cache (Character +0x44..+0x4c) while CityRender's player clock holds -1. Character::setAnimation
// 0x2f1d91 leaves the cache alone (it stores +0x7c, +0x80..+0x88, +0x8c, +0x90 and +0x94..+0x96 only), so a clip's first
// updateAnimation measures its root from the previous clip's last sample (0x2f34d8..0x2f3572). In the original that
// previous clip is PlayerTest's idle 165 or run 188 / 189, which play on the clock and run updateAnimation each frame.
// CityRender plays them off the clock (the -1, drawn from the pose's walk and clipTimeMs), so the cache is set here to
// what their updateAnimation leaves: the Bip01-node root of the clip the pose draws at the clock's integer time (start +
// cursor % length). Without it a clip started from -1 would measure from a stale sample and jump on its first frame.
// OG-622: only for a playback without playerMoveOnClock; with it the idle and the run are on the clock and leave the
// cache themselves.
void cityPlayerOffClockRootCache(CityPlayback& playback, const CityOpening& opening)
{
    const auto& actor = openingPlayer(opening);
    const auto root = std::find_if(actor.model.nodes.begin(), actor.model.nodes.end(),
                                   [](const CityNode& node) { return node.name == "Bip01-node"; });
    if (root == actor.model.nodes.end()) return; // no +168 (unit fixtures only)
    const auto rootNode = static_cast<size_t>(root - actor.model.nodes.begin());
    const auto& pose = *playback.player;
    // The clip poseCityActors draws for the clock's -1 (getSpecificAnimation(188 / 165), OG-498).
    const auto* own = cityPlayerOwnClip(playback, actor, pose.walking);
    const auto* clip = own ? own : pose.walking ? &opening.run :
        actor.animations.empty() ? nullptr : &actor.animations.back().loop;
    if (!clip || clip->durationMs <= 0) return;
    for (const auto& channel : clip->channels)
        if (channel.transform == CityAnimationTransform::translation &&
            (channel.node ? *channel.node == rootNode : channel.target == "Bip01-node")) {
            const auto time = static_cast<int32_t>(std::fmod(pose.clipTimeMs, double(clip->durationMs)));
            playback.playerCombat.clock.cachedRoot =
                sampleRetailAnimationRoot(channel, time, RetailAnimationInterpolation::linear);
            return;
        }
}

void updatePlayerReaction(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain,
                          int32_t elapsed)
{
    auto& clock = playback.playerCombat.clock;
    // PlayerTest::updateAnim 0x303fe9: Character::updateAnimation only with +0x7c != -1 (0x303ffa; the animator +164 at
    // 0x304000 is the Player model's, always there), then switchAnim on its true (0x30400e).
    if (playback.player && clock.animation == -1 && playback.playerMoveOnClock) {
        // OG-622: a live player's -1 here is CityRender's (its door and seat clips are not on this clock; a new playback
        // has selected nothing yet): the original selected 165 there (switchAnim's 13..16 case, the Player's load). The
        // original's own -1 of a live player (17..21, 7 / 8, 87 / 88 / 162) becomes 164 below, in the frame it is stored.
        // A dead player's -1 (86 / 175) stays (0x3053f6: health).
        if (playback.playerHealth > 0) {
            MeleeNpc self(playback, opening, terrain,
                          MeleeBody{&playback.playerCombat, &*playback.player, &playback.playerHealth,
                                    &openingPlayer(opening), nullptr, "Player", true});
            self.combatSetAnimation(self.combatSpecificAnimation(165), 1.f, true, false, false);
        }
    } else if (playback.player && clock.animation == -1 && !cityOg614LegacyRootMotion()) {
        cityPlayerOffClockRootCache(playback, opening);
    }
    if (!playback.player || clock.animation == -1) return;
    MeleeBody player{&playback.playerCombat, &*playback.player, &playback.playerHealth, &openingPlayer(opening),
                     nullptr, "Player", true};
    bool last = false;
    if (cityOg614LegacyRootMotion() || player.actor->model.nodes.empty()) {
        // OPENGANGSTAR_OG614_LEGACY_ROOT_MOTION=1, or a Player actor with no scene at all (CityActor::model without a node:
        // unit fixtures only; CityRender always loads the Player's model, and PlayerTest::switchContext always constructs
        // its scene and binds Bip01, so the original has no such Character): the clock steps alone (0x2f34b4..0x2f34ce:
        // isAnimationLastFrame, cursor += elapsed * rate) with nothing to sample.
        const float advance = float(elapsed) * clock.rate;
        last = retailAnimationLastFrame(clock, advance);
        const float cursorBefore = clock.cursor;
        clock.cursor += advance;
        // OG-608: the jump-out clips' root motion (Character::updateAnimation 0x2f3489 with +149, case 9's setAnimation).
        if (cityOg614LegacyRootMotion() && clock.rootMotion && (clock.animation == 7 || clock.animation == 8))
            cityPlayerJumpOutRootMotion(playback, opening, terrain, cursorBefore, clock.cursor);
    } else {
        // OG-614: 0x30400a, the one body: the clock, isAnimationLastFrame, the root sample, the +149 velocity into the
        // player's body (integrated by this frame's world step, which follows), +156 and the root's setPosition.
        CityPlayerAnimationHost host(playback, opening);
        last = retailCharacterUpdateAnimation(host, float(elapsed));
    }
    if (!last) return;
    MeleeNpc self(playback, opening, terrain, player);
    if (clock.nextAnimation != -1) {
        self.combatSetAnimation(clock.nextAnimation, 1.f, true, true, false);
        clock.nextAnimation = -1;
        return;
    }
    const auto animation = clock.animation;
    if (!retailCharacterSwitchCombatAnimation(self.context().characterContext())) {
        // PlayerTest::switchAnim's own cases (the jump table at 0x303c0c: 213 words at the 0x303f34 literal's, over
        // switchCombatAnimation's false). OG-487: the car hits 17..21 (0x303cc0): vt+0xa0 setAnimation(-1, 1.0f, false,
        // false, false); then, as for 89, the common tail 0x303cac: PlayerTest +0xf0 (Character +236) &= ~0x200.
        // PlayerTest::Update's isCurrentAnimation(-1) with health then selects 164 (the get-up, 0x3053f6..0x305444).
        switch (animation) {
        case 17: case 18: case 19: case 20: case 21:
            meleeSetAnimation(player, -1, 1.f, false, false, false);
            playback.playerCombat.movementFlags &= ~0x200u;
            if (clock.animation == -1 && playback.playerHealth > 0)
                meleeSetAnimation(player, 164, 1.f, false, false, false);
            return;
        case 30: case 31: case 32: case 33:
            // OG-595: the thrown-out clip updateCarInteraction case 14 selected (0x303f0c): the native PlayerTest's switchAnim
            // stores +372 = 16 and clears this clock, as for the jump-out below; then the same tail and get-up.
            ++playback.playerThrownClipEnds;
            [[fallthrough]];
        case 7: case 8:
            // OG-608: the jump-out clips (0x303e76, the jump table's words for 7 and 8): the native PlayerTest's
            // switchAnim (RetailPlayer::switchAnim: alignRotationToSceneUp, +372 = 11 0x303ed0, setAnimation(-1, 1.0f,
            // false, false, false) 0x303eea, which clears this clock through CityPlayerCarHost), then the common tail
            // 0x303cac's +0xf0 &= ~0x200 on this clock's copy of the word; PlayerTest::Update's isCurrentAnimation(-1)
            // with health then selects 164 (the get-up, 0x3053f6..0x305444). The landing has no damage: neither
            // switchAnim's case nor Update's tail touches the health.
            if (!playback.playerCarSwitchAnim)
                throw std::logic_error("CityPlayback: the jump-out clip " + std::to_string(animation) +
                                       " ended without the native PlayerTest's switchAnim (no player car clips).");
            if (animation == 7 || animation == 8) ++playback.jumpOutClipEnds;
            playback.playerCarSwitchAnim();
            playback.playerCombat.movementFlags &= ~0x200u;
            if (clock.animation == -1 && playback.playerHealth > 0)
                meleeSetAnimation(player, 164, 1.f, false, false, false);
            return;
        case 190: case 193: case 198: case 204: case 207: case 212:
            // OG-622: the stop clips of PlayerTest::stopMoving and Character::Stop (190 / 193 and 204 / 207 are 198's and
            // 212's two-handed and rocket clips; PlayerTest.cpp:791): getSpecificAnimation(165), then Character::ready
            // 0x2f26ad with combatMode (+0x164) or targetLocked (+0x162); then the common tail.
            retailPlayerSwitchAnimToIdle(
                animation, playback.attackControl.combatMode, playback.playerTargetLocked || playback.locoLockTarget,
                [&](int32_t request) { return self.combatSpecificAnimation(request); },
                [&](int32_t id, float rate, bool loop, bool root, bool directional) {
                    return self.combatSetAnimation(id, rate, loop, root, directional);
                },
                [&](float speed) { retailCharacterReady(self.context().characterContext(), speed); });
            playback.playerCombat.movementFlags &= ~0x200u;
            return;
        // OG-504 (the OG-498 latent): every animation whose jump table word is the common tail's 0x303cac, and every
        // animation above 0xd4 (`cmp r3, #0xd4; bhi 0x303cac` at 0x303c0c), takes that tail alone: the combat idles 50 /
        // 55 / 59 / 64 / 73 / 89 (OG-496), and the idles and runs a deferred Character::goToIdle stored (OG-498: 166 /
        // 189 after a switch away from the two-handed gun, which getSpecificAnimation no longer maps to PlayerTest's
        // own idle). Only the table's other words (build/reviews/OG-504/logs/switchAnim_jumptable_full.txt) are cases
        // of their own; switchCombatAnimation takes 54, 58, 63 and 96 first, 17..21 are above.
        default:
            if (cityPlayerSwitchAnimOwnCase(animation))
                throw std::logic_error("CityPlayback: PlayerTest::switchAnim 0x303bb9's own case for the player's "
                                       "animation " + std::to_string(animation) + " is not ported.");
            playback.playerCombat.movementFlags &= ~0x200u;
            return;
        }
    }
    switch (animation) {
    case 86: case 87: case 88: case 162: case 175:
        if (clock.animation == -1 && playback.playerHealth > 0)
            meleeSetAnimation(player, 164, 1.f, false, false, false);
        break;
    default: break;
    }
}

// OG-622: CityRender's player as PlayerTest::move 0x3026b9's host: the Character clock and +0xf0 are playerCombat's, the
// scene node is the pose (its yaw), the camera words are the renderer's (walk's `forward`, CityPlayerMove).
class CityPlayerMoveHost final : public RetailPlayerMoveHost {
public:
    CityPlayerMoveHost(CityPlayback& p, const CityOpening& opening, const CityTerrain& t, const Vector& basis,
                       const CityPlayerMove& m)
        : playback(p), terrain(t), actor(openingPlayer(opening)), forward(basis), move(m),
          npc(p, opening, t,
              MeleeBody{&p.playerCombat, &*p.player, &p.playerHealth, &openingPlayer(opening), nullptr, "Player", true})
    {
    }
    int32_t currentAnimation() override { return npc.combatAnimation(); }
    int32_t carState() override { return move.carState; }
    int32_t speedMultiplier() override { return playback.playerCombat.clock.speedMultiplier; }
    void setAnimationRate(float rate) override { playback.playerCombat.clock.rate = rate; }
    bool groundIsWater() override
    {
        // The PhysicInfo's buffer is the ground triangle's under the pose; a terrain without navigation has no materials.
        const auto& triangle = playback.player->groundTriangle;
        if (!terrain.heightmap || !triangle || *triangle >= terrain.groundNavigation.size()) return false;
        return terrain.groundNavigation[*triangle].buffer ==
               static_cast<std::uint16_t>(
                   terrain.heightmap->navigation.materialBuffers[static_cast<size_t>(CityNavigation::Material::water)]);
    }
    bool weaponIsRocket() override { return npc.weapon().weaponType() == 7; }
    bool targetLocked() override { return move.target.has_value(); }
    std::optional<Vector> targetPosition() override { return move.target; }
    Vector position() override { return playback.player->position; }
    Vector moveBasis() override { return forward; }
    Vector front() override { return npc.combatFront(); }
    Vector right() override { return npc.combatRight(); }
    void turnNode(float radians) override
    {
        npc.combatSetRotation(retailActorQuaternionMultiply(npc.combatRotation(), retailSceneYawQuaternion(radians)));
    }
    Vector turnedFront(float radians) override
    {
        return retailVehicleRotate(retailSceneYawQuaternion(radians), front());
    }
    Vector normalize(const Vector& vector) override { return retailSceneNormalizeVector(vector); }
    int32_t specificAnimation(int32_t request) override { return npc.combatSpecificAnimation(request); }
    void setAnim(int32_t id, bool loop, bool rootMotion, bool mirror, float speed) override
    {
        MeleeBody self{&playback.playerCombat, &*playback.player, &playback.playerHealth, &actor, nullptr, "Player", true};
        cityPlayerSetAnim(self, id, loop, rootMotion, mirror, speed);
    }
    void playCurAnimFromStart() override { playback.playerCombat.clock.cursor = 0; }
    uint32_t& flags240() override { return playback.playerCombat.movementFlags; }
    float& unknown308() override { return playback.playerUnknown308; }
    float unknown336() override { return move.unknown336; }
    Vector& cameraOffset() override { return playback.playerCameraOffset; }
    Vector& facing() override { return playback.playerFacing; }

private:
    CityPlayback& playback;
    const CityTerrain& terrain;
    const CityActor& actor;
    Vector forward;
    const CityPlayerMove& move;
    MeleeNpc npc;
};

// The clips PlayerTest::move and stopMoving select with root motion (getSpecificAnimation's variants included).
bool cityPlayerStickClip(int32_t animation)
{
    switch (animation) {
    case 0: case 205: case 208:                       // walk to run
    case 148: case 149: case 150: case 154: case 155: case 156: case 173: // backwards
    case 179: case 167: case 170: case 180: case 168: case 171: // idle to run, to walk
    case 188: case 189: case 192: case 202: case 203: case 206: // run, walk
    case 198: case 190: case 193: case 200: case 191: case 194: // run to idle, to walk
    case 212: case 204: case 207: return true;        // walk to idle
    default: return false;
    }
}

// CityRender's ground and wall guards on the stick's root velocity (cityPlayerRunStep's, OG-485: its world has no wall
// shapes for a Character): the frame's step of `elapsed` ms must end on ground and cross no wall; else its X or its Y part
// alone; else the body stands. An allowed step keeps updateAnimation's velocity as stored.
void cityPlayerGuardStickRun(CityPlayback& playback, const CityTerrain& terrain, int32_t elapsed)
{
    const auto& clock = playback.playerCombat.clock;
    if (!playback.playerMoveOnClock || !playback.player || elapsed <= 0 || playback.playerMoveToRun ||
        !clock.rootMotion || !cityPlayerStickClip(clock.animation))
        return;
    auto* const body = cityPlayerWalkBody(playback);
    if (!body) return;
    const auto velocity = body->linearVelocity();
    const float seconds = float(elapsed) * 0.001f;
    const auto clear = [&](float x, float y) {
        if (x == 0 && y == 0) return false;
        const auto& pose = *playback.player;
        auto next = add(pose.position, {x * 100.f * seconds, y * 100.f * seconds, 0});
        next[2] = pose.groundZ();
        const auto hit = terrain.groundContact(next, pose.groundTriangle);
        if (!hit) return false;
        next[2] = pose.stepZ(hit->height);
        return !crossesWall(terrain, pose.position, next, 28);
    };
    if ((velocity[0] == 0 && velocity[1] == 0) || clear(velocity[0], velocity[1])) return;
    if (clear(velocity[0], 0)) body->setLinearVelocity(velocity[0], 0);
    else if (clear(0, velocity[1])) body->setLinearVelocity(0, velocity[1]);
    else body->setLinearVelocity(0, 0);
}
} // namespace

static bool cityPlayerStickMove(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain,
                                std::array<float, 2> input, const std::array<float, 3>& forward,
                                const CityPlayerMove& move)
{
    // The virtual stick's EvStickMove (AnalogStick.cpp): direction = -atan2(x, y) with y up (0 or pi with no x),
    // magnitude the length up to 1.
    const float x = input[0], y = input[1];
    const float direction = x == 0 ? (y > 0 ? 0.f : 3.1415927f)
                                   : -static_cast<float>(std::atan2(static_cast<double>(x), static_cast<double>(y)));
    CityPlayerMoveHost host(playback, opening, terrain, forward, move);
    return retailPlayerMove(host, direction, std::min(std::hypot(x, y), 1.f));
}

void CityPlayback::playerStopMoving(const CityOpening& opening, bool fast)
{
    if (!player) return;
    player->walking = false;
    if (!playerMoveOnClock) return;
    const auto& actor = openingPlayer(opening);
    MeleeBody self{&playerCombat, &*player, &playerHealth, &actor, nullptr, "Player", true};
    retailPlayerStopMoving(
        playerCombat.movementFlags, fast,
        [&](int32_t request) { return cityPlayerSpecificAnimation(*this, actor, request); },
        [&](int32_t id, bool loop, bool rootMotion, bool mirror, float speed) {
            cityPlayerSetAnim(self, id, loop, rootMotion, mirror, speed);
        });
}

void CityPlayback::playerCharacterStop(const CityOpening& opening)
{
    if (!player) return;
    player->walking = false;
    if (!playerMoveOnClock) return;
    const auto& actor = openingPlayer(opening);
    MeleeBody self{&playerCombat, &*player, &playerHealth, &actor, nullptr, "Player", true};
    retailCharacterStop(
        playerCombat.movementFlags, [&](int32_t request) { return cityPlayerSpecificAnimation(*this, actor, request); },
        [&](int32_t id, float rate, bool loop, bool root, bool directional) {
            return meleeSetAnimation(self, id, rate, loop, root, directional);
        });
}

void CityPlayback::playerRespawnAnimation(const CityOpening& opening)
{
    if (!player || !playerMoveOnClock) return;
    MeleeBody self{&playerCombat, &*player, &playerHealth, &openingPlayer(opening), nullptr, "Player", true};
    retailPlayerRespawnAnimation(
        [&](int32_t id, float rate, bool loop, bool root, bool directional) {
            return meleeSetAnimation(self, id, rate, loop, root, directional);
        },
        playerCombat.clock.nextAnimation);
}

// ---------------------------------------------------------------- OG-485: the Characters' bodies
namespace {
// The Character an Entry names, as the melee code reaches it (NULL: it is gone).
std::optional<MeleeBody> cityCharacterMeleeBody(const CityCharacterBodies& bodies, const CityCharacterBodies::Entry& e)
{
    auto& p = *bodies.playback;
    const auto& opening = *bodies.opening;
    if (e.pedestrian) return cityPedestrianMeleeBody(p, e); // OG-489
    if (e.player) {
        if (!p.player) return std::nullopt;
        return MeleeBody{&p.playerCombat, &*p.player, &p.playerHealth, &openingPlayer(opening), nullptr, "Player", true};
    }
    if (e.payphone) {
        if (!p.payphonePursuer || !p.payphoneAttack || "payphone:" + p.payphoneAttack->attacker != e.name)
            return std::nullopt;
        return MeleeBody{&p.payphoneMelee, &*p.payphonePursuer, &p.payphoneOpponentHealth,
                         meleeActorNamed(opening, p.payphoneAttack->attacker), nullptr, p.payphoneAttack->attacker, false};
    }
    const auto found = p.locoOpponents.find(e.name);
    if (found == p.locoOpponents.end()) return std::nullopt;
    return MeleeBody{&found->second.melee, &found->second.pose, &found->second.health,
                     meleeActorNamed(opening, e.name), &found->second, e.name, false};
}

MeleeBody cityCharacterNeed(const CityCharacterBodies::Entry& e, const char* callee)
{
    auto body = cityCharacterMeleeBody(*e.owner, e);
    if (!body || !body->actor)
        throw std::logic_error(std::string("OG-485: ") + callee + " reached the body of a Character that is gone (" +
                               e.name + ").");
    return *body;
}

// The clips that take the player out of a car on the player's Character clock: the jump-out 7 / 8 (OG-608) and the
// thrown-out 30..33 (OG-595).
bool cityPlayerLeavesCarOnClock(int32_t animation)
{
    return animation == 7 || animation == 8 || (animation >= 30 && animation <= 33);
}

bool cityCharacterCollisionsRemoved(const CityPlayback& p)
{
    // Character::getInVehicle 0x2f390d's removeCollisions (the entry's start) until Character::Update's
    // resetCollisions after the exit clips (0x2f4116..0x2f4154): CityRender's door action and the seat. OG-608: the
    // jump-out leaves the seat at case 9 with PlayerTest::stopDriving's +260 set; PlayerTest::Update resets the
    // collisions (0x30558c) only once the current animation is none of 13..16, 30..33, 7, 8: the jump-out clips on the
    // player's clock.
    // OG-595: the thrown-out player's too, from the seat point on (placeThrownOutPlayer).
    const auto jumpOutClip = cityPlayerLeavesCarOnClock(p.playerCombat.clock.animation);
    return (p.vehicle && (p.vehicle->occupied || p.vehicle->doorAction)) || (p.player && (jumpOutClip || p.playerThrownOut));
}

// The NPC part of NPC::Update 0x2ffe0d for a Character with a body: its pose follows the body (NPC::UpdateSceneNode
// 0x2fffce: Character::updatePosition), and alive its velocity is zeroed (0x2ffef4..0x2ffefc) before
// Character::updateAnimation's root motion sets it again. NULL: the Character has no body.
CityCharacterBody* cityCharacterBodyOf(CityPlayback& playback, const MeleeBody& self)
{
    auto* bodies = playback.characterBodies.get();
    if (!bodies) return nullptr;
    auto* e = bodies->find(self.player ? std::string("Player")
                                       : self.melee == &playback.payphoneMelee ? "payphone:" + self.name : self.name);
    return e && e->body && e->body->alive() ? e->body.get() : nullptr;
}

CityCharacterBody* cityNpcBodyUpdate(CityPlayback& playback, const MeleeBody& self)
{
    auto* bodies = playback.characterBodies.get();
    if (!bodies || self.player) return nullptr;
    auto* e = bodies->find(self.melee == &playback.payphoneMelee ? "payphone:" + self.name : self.name);
    if (!e || !e->body || !e->body->alive()) return nullptr;
    e->updated = true;
    e->sync();
    e->readBack();
    if (*self.health > 0) e->body->zeroNpcVelocity();
    return e->body.get();
}
} // namespace

namespace {
// OG-442: the pedestrian an Entry names (its renderer slot's pose and NPC words); throws when the slot is empty.
CityPlayback::PedestrianSlot cityPedestrianSlot(const CityCharacterBodies::Entry& e)
{
    auto& p = *e.owner->playback;
    if (!p.pedestrian) throw std::logic_error("OG-442: a SpawnPoint pedestrian's body without the renderer's SpawnPoint slots.");
    return p.pedestrian(*e.pedestrian);
}

CityPedestrianNpc& cityPedestrianNeed(const CityCharacterBodies::Entry& e, const char* callee)
{
    const auto slot = cityPedestrianSlot(e);
    if (!slot.pose || !slot.npc)
        throw std::logic_error(std::string("OG-442: ") + callee + " reached the body of a SpawnPoint pedestrian whose slot " +
                               std::to_string(*e.pedestrian) + " is empty.");
    return *slot.npc;
}

const CityNpcRecord& cityPedestrianRecord(const CityPedestrianNpc& npc)
{
    if (!npc.actor || !npc.actor->npcRecord)
        throw std::logic_error("OG-442: a SpawnPoint pedestrian without its metatype's NPC record (NPC::Load).");
    return *npc.actor->npcRecord;
}

// OG-501: NPC::goToNextPoint 0x2fe085 of a SpawnPoint pedestrian (its CivPassiveController's state 1: the constructor
// 0x340c75 and switchState(1) 0x340b6d; NPC::Update's 0x30029a after a flee). The original's NPC::getNextPoint 0x2fdff1
// takes, for an NPC without a path, PhysicAttributes::GetNextRandomPos(0, 0, GetPosition()) (an lrand48 roll), sets
// +356 |= 0x400000 and runs NPC::goToLocation 0x2fd479: with 0x8000 NPC::runToLocation (setMovementMode's
// +356 & 0xffffbfe2 | 2), else NPC::walkToLocation (& 0xffffbfe1 | 1), setDestination(point, 100) and
// Character::runToLocation / walkToLocation (+236 mode 4 / 2). CityRender's walk is the CityPedestrianWalk stand-in
// (VEHICLE.md "OG-442"), which keeps its own destination and clip and draws no lrand48, so only the part a native run left
// behind is written: setMovementMode's mask (flee's +356 4 goes; the run mask, chosen by 0x8000, keeps 2 and 0x8000, the
// walk mask clears 2) and, ending NPC::flee's Character::runToLocation (+236 mode 4), walkToLocation's mode 2, so the
// stand-in walk takes the pedestrian again. A pedestrian that never ran (its spawn's constructor call) keeps NPC::init's
// words. Not modelled (open item, OG-442's stand-in): getNextPoint's GetNextRandomPos and its lrand48 roll, the 0x8000
// run to that point (the stand-in walks), 0x400000 and the walk's +356 1 / 2.
void cityPedestrianGoToNextPoint(CityPedestrianNpc& npc)
{
    auto& melee = npc.melee;
    if ((melee.movementFlags & 0xffu) != 4u && !(melee.flags356 & 0x17u)) return;
    melee.flags356 &= (melee.flags356 & 0x8000u) ? 0xffffbfe2u : 0xffffbfe1u;
    if ((melee.movementFlags & 0xffu) == 4u) melee.movementFlags = (melee.movementFlags & 0xffffff00u) | 2u;
}

// The pedestrian as an AIManager EventManager subject and a melee LevelObject identity (OG-489: its CityMeleeState, as
// a fight NPC's token; the body entry keeps it alive from the spawn to the despawn).
RetailLevelObject* cityPedestrianToken(const CityCharacterBodies::Entry& e)
{
    return meleeToken(cityPedestrianNeed(e, "a pedestrian's LevelObject identity").melee);
}

// The pedestrian of a body entry as the melee code reaches it (throws when its slot is empty).
MeleeBody cityPedestrianBody(const CityCharacterBodies::Entry& e, const char* callee)
{
    cityPedestrianNeed(e, callee);
    const auto body = cityPedestrianMeleeBody(*e.owner->playback, e);
    if (!body) throw std::logic_error(std::string("OG-489: ") + callee + " reached a SpawnPoint pedestrian without its actor.");
    return *body;
}

// OG-489: the MeleeNpc of a pedestrian's body entry (Character::switchAnim, NPC::die, the EvNPC raises). MeleeNpc's
// Weapon words read the retail Weapon metatypes (CityPayphoneRoute::weaponMetatypes, the load's one copy).
MeleeNpc cityPedestrianMelee(const CityCharacterBodies::Entry& e, const MeleeBody& body)
{
    const auto& opening = *e.owner->opening;
    if (!opening.payphone)
        throw std::logic_error("OG-489: a SpawnPoint pedestrian's NPC code without the retail Weapon metatypes (the "
                               "payphone route's).");
    return MeleeNpc(*e.owner->playback, opening, *e.owner->terrain, body);
}

// EventManager::raise(EvNPC {16, state, the pedestrian}) 0x35494d through the session's AIManager (CityPlayback::ai): the
// WantedLevelManager first (it reads the subject's NPC +428: the pedestrian side of the manager), then every controller
// in attach order.
void cityPedestrianRaise(CityCharacterBodies::Entry& e, std::int32_t state)
{
    auto& p = *e.owner->playback;
    CityPlayback::AiScope scope(p, *e.owner->opening, *e.owner->terrain);
    scope.manager().raise(RetailAiEvent(16, state, cityPedestrianToken(e)));
}

// NPC::applyDamage 0x2fed91 (vt+0x84) with a car source (Character::hitByCar, NPC::Update's isUnderCar damage): only with
// LevelObject +4 bit 2 (0x2fed96), health -= amount (no clamp), then NPC::notifyAttacked 0x2fed45: SetTarget(source)
// (vt+0xdc), then EvNPC 9.
void cityPedestrianApplyDamage(CityCharacterBodies::Entry& e, CityPedestrianNpc& npc, int32_t amount,
                               const RetailVehicle& car)
{
    if (!(npc.melee.flags4 & 4u)) return;
    npc.health -= amount;
    cityNpcSetTarget(*e.owner->playback, npc.melee, npc.metatype, &car, std::nullopt);
    cityPedestrianRaise(e, 9);
}

// PlayerTest::onObjectKilled 0x304c05 of an NPC the player's car killed (retailPlayerOnKilledNpc): the kill line on the
// renderer's SoundManager queue and EvPlayer(22, state) through the renderer's receivers (CityPlayback::playerEvent).
void cityPlayerOnNpcKilled(CityPlayback& p, std::int32_t category428, std::uint32_t flags4)
{
    if (!p.random48) throw std::logic_error("OG-442: PlayerTest::onObjectKilled's lrand48 without the application stream.");
    if (!p.playerEvent) throw std::logic_error("OG-442: PlayerTest::onObjectKilled's EvPlayer(22) without the renderer's receivers.");
    const auto state = retailPlayerOnKilledNpc(category428, flags4,
                                               [&](std::int32_t sound) { p.meleeSounds.push_back(sound); }, *p.random48);
    p.playerEvent(state);
}

// OG-489: NPC::isUnderCar 0x2fde51 with a +196 car: the position inside Vehicle::getCollisionRect(corners, 50) 0x30ae3d
// (each edge's cross product not below 0). A disabled car (`car` NULL: one that left CityRender's world, the original's
// despawned pooled Vehicle) leaves the pre-zeroed corners (0x2fde70), inside which every point is.
bool cityNpcIsUnderCar(RetailVehicle* car, const std::array<float, 3>& pos)
{
    std::array<RetailActorHeadingPoint, 4> c{};
    if (car && car->enabled()) {
        auto& vehicle = *car;
        if (!vehicle.body())
            throw std::logic_error("OG-489: Vehicle::getCollisionRect 0x30ae3d reads the body (+632) shape list without a "
                                   "body (original NULL dereference).");
        c = retailVehicleCollisionCorners(*vehicle.body()); // the hull, the last shape of the list (OG-681)
        retailVehicleCollisionMargin(c, vehicle.getRight(), vehicle.getFront(), 50.f);
    }
    const auto side = [&](const RetailActorHeadingPoint& a, const RetailActorHeadingPoint& b) {
        const float dX = pos[0] - a[0], dY = pos[1] - a[1];
        const float eX = b[0] - a[0], eY = b[1] - a[1];
        return dY * eX - eY * dX;
    };
    if (side(c[0], c[1]) < 0.f) return false;
    if (side(c[1], c[2]) < 0.f) return false;
    if (side(c[2], c[3]) < 0.f) return false;
    return !(side(c[3], c[0]) < 0.f);
}

// NPC::SetTarget 0x3009d1 (vt+0xdc) on a CityRender NPC (OG-489: a SpawnPoint pedestrian; OG-487: also a fight NPC or the
// payphone attacker), `metatype` its LevelObject::GetMetatype: a car (`car`), a Character (`character`, a melee body's
// name) or nothing (both empty: a cleared target).
void cityNpcSetTarget(CityPlayback& p, CityMeleeState& melee, std::int32_t metatype, const RetailVehicle* car,
                      const std::optional<std::string>& character)
{
    const bool object = car || character;
    // 0x3009e4: a cop whose +236 has 0x400 with a vehicle (vt+0xbc getVehicle; a SpawnPoint pedestrian has none, Character
    // +188 NULL; no CityRender fight NPC rides either) goes straight to the store; otherwise, with no target yet (+260
    // NULL) and a new one, the alert line (retailNpcCopAlertSound over lrand48(), 0x300a72; SoundManager +140 = 1,
    // playEx(id, NULL, false, 1.0f, 0, true, 1.0f, NULL), +140 = 0).
    if (retailNpcIsCopMetatype(metatype) && !melee.vehicleTarget && !melee.target && object) {
        if (!p.random48) throw std::logic_error("OG-442: NPC::SetTarget's lrand48 (0x300a72) without the application stream.");
        const auto sound = retailNpcCopAlertSound(static_cast<std::int32_t>(p.random48->lrand48()));
        if (sound >= 0) p.meleeSounds.push_back(sound);
    }
    melee.vehicleTarget = car; // 0x300a04: +260
    melee.target = character;
    // 0x300a0e: +356 & 0x2800 (NPC::goToVehicle's): a NULL target clears both bits; a car (s_type 3, not GetPlayer() + 4)
    // leaves them; the player and a Character (s_type 5) clear them unless they ride (+236 0x400 with a vehicle).
    if (melee.flags356 & 0x2800u) {
        const bool clear = !object || (character && !(*character == "Player" ? p.playerSeatedInHeldCar()
                                                                             : cityNpcRides(p, *character)));
        if (clear) melee.flags356 &= 0xffffd7ffu;
    }
}

// NPC::setHitByCar(true) 0x2fef75: +356 |= 0x400, Character::setVehicle(NULL) (vt+0xb8; OG-595: the car the NPC was on its
// way to), AchievementManager::recordRanOverPed 0x345a49.
void cityNpcSetHitByCar(CityPlayback& p, CityMeleeState& melee)
{
    melee.flags356 |= 0x400u;
    melee.approachVehicle.reset();
    if (!p.recordRanOverPed)
        throw std::logic_error("OG-442: NPC::setHitByCar(true)'s AchievementManager::recordRanOverPed without the renderer's "
                               "AchievementManager.");
    p.recordRanOverPed();
}

// NPC::Update 0x2ffe0d's down part (0x2fff04) of a down CityRender NPC with health (OG-489: a SpawnPoint pedestrian's;
// OG-487: also a fight NPC's or the payphone attacker's): NPC::UpdateCarPosIfUnderWheel 0x2fe785, +448 += elapsed, then
// NPC::isUnderCar 0x2fde51 over the +196 car (`body`'s hitByVehicle / lastHitVehicle; no body: none): past 999 ms vt+0x84
// applyDamage(int(getMaxHealth() * 0.29999998f), +196, true) (`applyDamage`) and +448 = 0; not under it and not in 164:
// +196 = 0 and past 2999 ms setAnimation(164, 1.0f, false, false, false) (0x300760) and +448 = 0.
void cityNpcDownUpdate(MeleeBody self, CityCharacterBody* body, const std::array<float, 3>& position, int32_t elapsed,
                       int32_t maxHealth, const std::function<void(std::int32_t, RetailVehicle&)>& applyDamage)
{
    auto& melee = *self.melee;
    const bool hit = body && body->hitByVehicle(); // +196 (isUnderCar's NULL test)
    auto* car = hit ? body->lastHitVehicle() : nullptr;
    // UpdateCarPosIfUnderWheel's store of the skin box's top into a wheel inside the box (Vehicle +656 + 4 i): CityRender
    // keeps no skinned box for a Character (Entry::box), so no wheel is lifted (VEHICLE.md "OG-489").
    melee.downMs += elapsed;
    if (hit && cityNpcIsUnderCar(car, position)) {
        if (melee.downMs > 999) {
            const auto damage = static_cast<std::int32_t>(static_cast<float>(maxHealth) * 0.29999998211860657f);
            if (!car)
                throw std::logic_error("OG-489: NPC::Update's isUnderCar damage names a car that left the world (its "
                                       "NPC::notifyAttacked SetTarget reads the despawned Vehicle).");
            applyDamage(damage, *car);
            melee.downMs = 0;
        }
    } else if (melee.clock.animation != 164) {
        if (body) body->clearHitByVehicle();
        if (melee.downMs > 2999) {
            meleeSetAnimation(self, 164, 1.f, false, false, false);
            melee.downMs = 0;
        }
    }
}

CityPedestrianNpc& cityPedestrianOf(CityPlayback& p, const MeleeBody& body)
{
    if (!body.pedestrian || !p.pedestrian) throw std::logic_error("OG-489: a melee body that is no SpawnPoint pedestrian.");
    const auto slot = p.pedestrian(*body.pedestrian);
    if (!slot.npc) throw std::logic_error("OG-489: a SpawnPoint pedestrian whose slot is empty.");
    return *slot.npc;
}
} // namespace

CityPlayerPose* CityCharacterBodies::Entry::pose() const
{
    if (pedestrian) return cityPedestrianSlot(*this).pose;
    const auto body = cityCharacterMeleeBody(*owner, *this);
    return body ? body->pose : nullptr;
}

void CityCharacterBodies::Entry::sync()
{
    auto* p = pose();
    if (!p || !body || !body->alive() || body->collisionsRemoved()) return;
    const std::array<float, 2> xy{p->position[0], p->position[1]};
    if (synced && *synced == xy) return;
    // OG-697: a SpyTarget's step (under a metre) is a walk; anything longer is Character::SetPosition.
    const auto opponent = player || payphone ? owner->playback->locoOpponents.end() : owner->playback->locoOpponents.find(name);
    if (synced && opponent != owner->playback->locoOpponents.end() && opponent->second.spied &&
        std::hypot(xy[0] - (*synced)[0], xy[1] - (*synced)[1]) < 100.f)
        body->walk(p->position);
    else
        body->place(p->position);
    synced = xy;
}

void CityCharacterBodies::Entry::readBack()
{
    auto* p = pose();
    if (!p || !body || !body->alive()) return;
    const auto xy = body->positionCm();
    if (p->position[0] != xy[0] || p->position[1] != xy[1]) {
        std::array<float, 3> next{xy[0], xy[1], p->groundZ()};
        const float z = p->position[2];
        if (const auto hit = owner->terrain->groundContact(next, p->groundTriangle)) {
            p->groundTriangle = hit->triangle;
            // OG-644: PhysicAttributes::GetHeight 0x31ff49 at GetPosition(): the higher of the ground and the Jump ramp
            // the ContactFilter stored for this body (from 1500 cm the ramp is dropped).
            next[2] = body->composeHeight({xy[0], xy[1], z}, hit->height);
            p->ramp.reset();
            if (next[2] > hit->height) p->ramp = CityPlayerPose::Ramp{next[2], hit->height};
        } else {
            next[2] = z;
        }
        p->position = next;
    }
    synced = xy;
}

std::array<float, 3> CityCharacterBodies::Entry::front()
{
    if (pedestrian) {
        cityPedestrianNeed(*this, "ContactListener GetFront");
        return meleeFront(meleeRotation(pose()->yaw));
    }
    return meleeFront(meleeRotation(cityCharacterNeed(*this, "ContactListener GetFront").pose->yaw));
}

std::array<float, 3> CityCharacterBodies::Entry::right()
{
    if (pedestrian) {
        cityPedestrianNeed(*this, "ContactListener GetRight");
        return meleeRight(meleeRotation(pose()->yaw));
    }
    return meleeRight(meleeRotation(cityCharacterNeed(*this, "ContactListener GetRight").pose->yaw));
}

bool CityCharacterBodies::Entry::dying()
{
    // Character::isDying 0x2f15a1: 86 or 175.
    if (pedestrian) {
        const auto a = cityPedestrianNeed(*this, "ContactListener isDying").melee.clock.animation;
        return a == 86 || a == 175;
    }
    const auto a = cityCharacterNeed(*this, "ContactListener isDying").melee->clock.animation;
    return a == 86 || a == 175;
}

bool CityCharacterBodies::Entry::dead()
{
    if (pedestrian) return cityPedestrianNeed(*this, "ContactListener isDead").health <= 0;
    return *cityCharacterNeed(*this, "ContactListener isDead").health <= 0;
}
std::int32_t CityCharacterBodies::Entry::health()
{
    if (pedestrian) return cityPedestrianNeed(*this, "ContactListener getHealth").health;
    return *cityCharacterNeed(*this, "ContactListener getHealth").health;
}

namespace {
// OG-442: Character::hitByCar 0x2f6299 on a SpawnPoint pedestrian (an NPC): its vt calls over the NPC words. OG-489: the
// clip on the pedestrian's Character clock, NPC::die(false) 0x2ff01d.
struct CityPedestrianHitByCar final : RetailHitByCarVictim {
    CityCharacterBodies::Entry& e;
    CityPedestrianNpc& npc;
    const RetailVehicle& car;
    MeleeBody body;
    CityPedestrianHitByCar(CityCharacterBodies::Entry& entry, CityPedestrianNpc& n, const RetailVehicle& c)
        : e(entry), npc(n), car(c), body(cityPedestrianBody(entry, "ContactListener Character::hitByCar"))
    {
    }
    std::uint32_t movementFlags() override { return npc.melee.movementFlags; }
    bool isPlayer() override { return false; }
    // Character::getMaxHealth 0x2f146d: +0xd8, NPC::Load's record +0x60 (0x2fdd20).
    std::int32_t maxHealth() override { return cityPedestrianRecord(npc).fields[6]; }
    // vt+0x84 NPC::applyDamage(amount, the car, true) 0x2fed91 (the flag unread there).
    void applyDamage(std::int32_t amount, bool) override { cityPedestrianApplyDamage(e, npc, amount, car); }
    std::int32_t health() override { return npc.health; }
    // vt+0xa0 Character::setAnimation(id, speed, false, true, false) 0x2f1d91 on the pedestrian's clock (OG-489).
    void setAnimation(std::int32_t id, float speed) override { meleeSetAnimation(body, id, speed, false, true, false); }
    // vt+0xa8 NPC::die(false) 0x2ff01d (OG-489: retailNpcDie).
    void die() override
    {
        auto melee = cityPedestrianMelee(e, body);
        retailNpcDie(melee.context(), false);
    }
    void setNpcHitByCar() override { cityNpcSetHitByCar(*e.owner->playback, npc.melee); }
    void setPlayerHitByCar() override { throw std::logic_error("OG-442: setPlayerHitByCar on a SpawnPoint pedestrian."); }
    void playSound(std::int32_t) override { throw std::logic_error("OG-442: the player's hit line on a SpawnPoint pedestrian."); }
    std::int32_t lrand48() override { throw std::logic_error("OG-442: the player's hit-line lrand48 on a SpawnPoint pedestrian."); }
};
} // namespace

void CityCharacterBodies::Entry::hitByCar(std::int32_t direction, float amount, RetailVehicle& car)
{
    auto& p = *owner->playback;
    if (pedestrian) {
        CityPedestrianHitByCar victim{*this, cityPedestrianNeed(*this, "ContactListener Character::hitByCar"), car};
        ++p.characterCarHits;
        ++p.pedestrianCarHits;
        retailCharacterHitByCar(victim, direction, amount);
        return;
    }
    // The player (PlayerTest) or, OG-487, a fight NPC or the payphone attacker (an NPC over its CityFightOpponent or
    // payphone words).
    struct Victim final : RetailHitByCarVictim {
        CityCharacterBodies::Entry& e;
        CityPlayback& p;
        MeleeBody b;
        RetailVehicle& car;
        Victim(CityCharacterBodies::Entry& entry, MeleeBody body, RetailVehicle& c)
            : e(entry), p(*entry.owner->playback), b(std::move(body)), car(c)
        {
        }
        MeleeNpc npc() { return MeleeNpc(p, *e.owner->opening, *e.owner->terrain, b); }
        std::uint32_t movementFlags() override
        {
            if (b.player) return p.vehicle && p.vehicle->occupied ? 0x10000u : 0u; // +236 0x10000: seated
            return b.melee->movementFlags;
        }
        bool isPlayer() override { return b.player; }
        // Character::getMaxHealth 0x2f146d: +0xd8. OG-487: an NPC's is NPC::Load's record +0x60 (0x2fdd20), the
        // health its spawn gave it (CityActor::npcHealth is the same record word).
        std::int32_t maxHealth() override
        {
            if (b.player) return CityPlayback::playerMaxHealth;
            return npc().record().fields[6];
        }
        // vt+0x84: PlayerTest::applyDamage 0x30142d (the armour skipped with the flag) or, OG-487, NPC::applyDamage(amount,
        // the car, true) 0x2fed91 (the flag unread there): the damage, then NPC::notifyAttacked of the car.
        void applyDamage(std::int32_t amount, bool bypass) override
        {
            if (b.player) {
                p.damagePlayer(amount, bypass);
                return;
            }
            if (!meleeNpcApplyDamage(b, amount)) return;
            auto victim = npc();
            meleeNotifyAttackedByCar(victim, car);
        }
        std::int32_t health() override { return *b.health; }
        void setAnimation(std::int32_t id, float speed) override { meleeSetAnimation(b, id, speed, false, true, false); }
        // vt+0xa8 NPC::die(false) 0x2ff01d (OG-487: retailNpcDie, as a pedestrian's).
        void die() override
        {
            if (b.player) throw std::logic_error("OG-487: Character::hitByCar's NPC::die of the player.");
            auto victim = npc();
            retailNpcDie(victim.context(), false);
        }
        // NPC::setHitByCar(true) 0x2fef75 (OG-487: cityNpcSetHitByCar, as a pedestrian's).
        void setNpcHitByCar() override { cityNpcSetHitByCar(p, *b.melee); }
        void setPlayerHitByCar() override { p.playerHitByCar = true; } // GetPlayer() +384 = 1
        void playSound(std::int32_t id) override { p.meleeSounds.push_back(id); }
        std::int32_t lrand48() override
        {
            if (!p.random48) throw std::logic_error("OG-485: Character::hitByCar's lrand48 without the application stream.");
            return static_cast<std::int32_t>(p.random48->lrand48());
        }
    } victim{*this, cityCharacterNeed(*this, "ContactListener Character::hitByCar"), car};
    ++p.characterCarHits;
    if (!player) ++p.fightNpcCarHits;
    retailCharacterHitByCar(victim, direction, amount);
}

void CityCharacterBodies::Entry::setTarget(RetailVehicle& car)
{
    auto& p = *owner->playback;
    if (pedestrian) {
        auto& npc = cityPedestrianNeed(*this, "ContactListener NPC::SetTarget");
        cityNpcSetTarget(p, npc.melee, npc.metatype, &car, std::nullopt);
        return;
    }
    // OG-487: a fight NPC's or the payphone attacker's NPC::SetTarget 0x3009d1 (vt+0xdc) of the car (MeleeNpc's: the
    // player's held car is the player).
    if (player) throw std::logic_error("OG-487: ContactListener::Add's NPC::SetTarget of the player.");
    MeleeNpc npc(p, *owner->opening, *owner->terrain, cityCharacterNeed(*this, "ContactListener NPC::SetTarget"));
    npc.npcSetTargetCar(car);
}

void CityCharacterBodies::Entry::lockPlayerControls() { owner->playback->controlLock(); } // CControlManager::lock

void CityCharacterBodies::Entry::killedByPlayerVehicle()
{
    // OG-442: PlayerTest::onObjectKilled 0x304c05 of an NPC the player's car killed (retailPlayerOnKilledNpc).
    auto& p = *owner->playback;
    if (player) throw std::logic_error("OG-442: PlayerTest::onObjectKilled of the player.");
    if (pedestrian) {
        auto& npc = cityPedestrianNeed(*this, "PlayerTest::onObjectKilled");
        cityPlayerOnNpcKilled(p, cityPedestrianRecord(npc).fields[0], npc.melee.flags4);
        return;
    }
    const auto b = cityCharacterNeed(*this, "PlayerTest::onObjectKilled");
    MeleeNpc npc(p, *owner->opening, *owner->terrain, b);
    if (!b.actor->npcRecord) throw std::logic_error("OG-442: PlayerTest::onObjectKilled of " + b.name + " without its NPC record.");
    cityPlayerOnNpcKilled(p, npc.combatCategory428(), b.melee->flags4);
}

std::uint32_t CityCharacterBodies::Entry::playerCarState372()
{
    auto& p = *owner->playback;
    if (!p.playerCarState372)
        throw std::logic_error("OG-485: ContactListener::Add's PlayerTest +372 read without the renderer's PlayerTest.");
    return static_cast<std::uint32_t>(p.playerCarState372());
}

std::int32_t CityCharacterBodies::Entry::npcCategory428()
{
    if (pedestrian) return cityPedestrianRecord(cityPedestrianNeed(*this, "ContactListener NPC +428")).fields[0];
    const auto b = cityCharacterNeed(*this, "ContactListener NPC +428");
    MeleeNpc npc(*owner->playback, *owner->opening, *owner->terrain, b);
    return npc.combatCategory428();
}

// NPC +300 getPathToFollow: no CityPlayback fight NPC follows a path (NULL). OG-442: nor does a SpawnPoint pedestrian:
// only a script's setPathToFollow stores one, and NPC::goToNextPoint without it walks to GetNextRandomPos points.
bool CityCharacterBodies::Entry::npcHasPathToFollow() { return false; }

std::uint32_t CityCharacterBodies::Entry::npcFlags356()
{
    if (pedestrian) return cityPedestrianNeed(*this, "ContactListener NPC +356").melee.flags356;
    return cityCharacterNeed(*this, "ContactListener NPC +356").melee->flags356;
}

std::array<float, 3> CityCharacterBodies::Entry::position()
{
    if (pedestrian) {
        cityPedestrianNeed(*this, "ContactListener GetPosition");
        return pose()->position;
    }
    return cityCharacterNeed(*this, "ContactListener GetPosition").pose->position;
}

std::array<float, 3> CityCharacterBodies::Entry::destination()
{
    if (pedestrian) {
        auto& npc = cityPedestrianNeed(*this, "ContactListener destination");
        if (!npc.destination)
            throw std::logic_error("OG-442: Character +destination of a SpawnPoint pedestrian (its controller's goToLocation "
                                   "store) is not ported.");
        return *npc.destination;
    }
    return cityCharacterNeed(*this, "ContactListener destination").melee->destination;
}

void CityCharacterBodies::Entry::setDestination(const std::array<float, 3>& point, std::int32_t limitCm)
{
    if (pedestrian) {
        // Character::setDestination 0x2f2105: the store. **Open (OG-442)**: CityPedestrianWalk, the stand-in for the
        // pedestrian's controller walk (goToLocation of GetNextRandomPos points), does not read it.
        auto& npc = cityPedestrianNeed(*this, "Character::setDestination");
        npc.destination = point;
        npc.destinationLimitSquared = limitCm * limitCm;
        // OG-501: the same Character words as MeleeNpc::npcSetDestination's (NPC::flee's store), which NPC::Update's
        // movement branch reads during a pedestrian's run of its own (ContactListener's reissued runToLocation).
        npc.melee.destination = point;
        npc.melee.destinationLimitSquared = limitCm * limitCm;
        return;
    }
    MeleeNpc npc(*owner->playback, *owner->opening, *owner->terrain, cityCharacterNeed(*this, "Character::setDestination"));
    npc.npcSetDestination(point, limitCm);
}

void CityCharacterBodies::Entry::runToLocation(const std::array<float, 3>& point)
{
    if (pedestrian) {
        // OG-501: ContactListener's reissueRun (+356 & 4: a pedestrian's NPC::flee) runs Character::runToLocation
        // 0x2f3fa5 toward the retargeted destination.
        auto npc = cityPedestrianMelee(*this, cityPedestrianBody(*this, "Character::runToLocation"));
        npc.npcCharacterRunToLocation(point);
        ++owner->playback->pedestrianRunReissues;
        return;
    }
    MeleeNpc npc(*owner->playback, *owner->opening, *owner->terrain, cityCharacterNeed(*this, "Character::runToLocation"));
    npc.npcCharacterRunToLocation(point);
}

void CityCharacterBodies::Entry::beforePhysics(CityCharacterBody& b)
{
    // ContactFilter::ShouldCollide's Box2DUserInfo reads (GetPosition().Z; the stored root height is 0 on CityRender's
    // poses, as meleeRayWorld's bodies had it) and a pose another owner placed (Character::SetPosition).
    sync();
    if (auto* p = pose()) b.setVertical(p->position[2], 0.0f, box.lowerCm, box.upperCm);
}

void CityCharacterBodies::Entry::afterPhysics(CityCharacterBody& b)
{
    // PlayerTest::UpdateSceneNode 0x302684 (0x2e0ad2), unless the player sits in a car (+240 & 0x400 and getVehicle).
    // OG-614: the jump-out clips 7 / 8 keep PlayerTest::stopDriving's removed collisions (+260) while their root velocity
    // (Character::updateAnimation 0x2f3489) drives the body, which UpdateSceneNode reads as on any other frame; the other
    // frames without collisions are CityRender's door action and seat, which place the pose themselves.
    auto& playback = *owner->playback;
    const auto clock = playback.playerCombat.clock.animation;
    // OG-595: the thrown-out clips 30..33 likewise.
    const bool jumpOut = !cityOg614LegacyRootMotion() && playback.player && cityPlayerLeavesCarOnClock(clock);
    if (!player || (b.collisionsRemoved() && !jumpOut)) return;
    // OG-635: the occupancy, not getVehicle (0x2e09dc). It is set from the entry's door placement on, frames before +0xf0
    // 0x400, and in the first of them the body still collides (the original's case 1 removed its collisions first,
    // 0x3041aa), so reading it back would move the player off the door by the car's push. Seated with getVehicle NULL,
    // the collisions are removed and the test above has returned.
    if (playback.vehicle && playback.vehicle->occupied) return;
    const auto before = playback.player ? std::optional(playback.player->position) : std::nullopt;
    readBack();
    // OG-595 deviation: the original's thrown-out player passes through a wall beside the car (no collisions, 0x30558c) and
    // collides again behind it. CityRender's root motion stops at walls (CityNpcAnimationHost), and so does this one.
    if (jumpOut && clock >= 30 && before && crossesWall(*owner->terrain, *before, playback.player->position, 28)) {
        playback.player->position = *before;
        b.place(*before);
        synced = std::array<float, 2>{(*before)[0], (*before)[1]};
    }
    if (jumpOut && before)
        playback.jumpOutRootTravelCm += std::hypot(playback.player->position[0] - (*before)[0],
                                                   playback.player->position[1] - (*before)[1]);
}

static CityCharacterBody* cityPlayerWalkBody(CityPlayback& playback)
{
    auto* bodies = playback.characterBodies.get();
    auto* body = bodies && bodies->player ? bodies->player->body.get() : nullptr;
    return body && body->alive() && !body->collisionsRemoved() ? body : nullptr;
}

RetailVehicle& CityPlayback::playerCarVehicle(const CityOpening& opening, const CityTerrain& terrain)
{
    if (!vehicle || !opening.vehicleActor)
        throw RetailScriptError("unbound host: PlayerTest::moveTo 0x00302361 without the CityPlayback car");
    auto& car = *vehicle;
    const auto& actor = opening.actors.at(*opening.vehicleActor);
    if (!car.physics || car.physicsContext != terrain.heightmap) {
        if (!terrain.heightmap)
            throw std::runtime_error("unbound: Vehicle::Load 0x30ff41 (the terrain has no retail heightmap)");
        if (!actor.vehicleRecord)
            throw std::runtime_error("unbound: Vehicle::Load 0x30ff41 (the vehicle actor " + actor.name +
                                     " has no Structs::Car record)");
        std::optional<CityNavigation::TriangleRef> ground;
        if (car.groundTriangle && *car.groundTriangle < terrain.groundNavigation.size())
            ground = terrain.groundNavigation[*car.groundTriangle];
        loadVehiclePhysics(actor, terrain, car, ground);
    }
    return car.physics->vehicle();
}

bool CityPlayback::playerDoorClear(const RetailVehicle& car, bool left)
{
    // PlayerTest +184 (collisionBody): the player's Box2D body, with or without its collisions (Character::
    // removeCollisions keeps the body); NULL without a player body or once its world went (OG-612, OG-615).
    auto* bodies = characterBodies.get();
    auto* body = bodies && bodies->player ? bodies->player->body.get() : nullptr;
    // Vehicle::isDoorClear 0x30a731 reads the door dummy word +316 / +320, which CityRender's loadScene stores as
    // Vehicle::Load 0x3101e8 / 0x3101f8 does (OG-610).
    return car.isDoorClear(left, body ? body->collisionBody() : nullptr);
}

void CityPlayback::checkPlayerDestination()
{
    auto* bodies = characterBodies.get();
    auto* body = bodies && bodies->player ? bodies->player->body.get() : nullptr;
    if (!body || !player)
        throw std::logic_error("OG-615: Character::CheckDestination 0x2f2135 without the player's body (PlayerTest +184).");
    // PlayerTest(b2World*) 0x3038ba..0x3038c8 allocates the player's PhysicAttributes (+0x1c) before its body, and
    // 0x303960..0x303966 gives the circle the group [+0x1c]->[0] + 1 (Character::initPhysic's 0x2f4580..0x2f458a for
    // the NPCs); canGoToPoint reads that index (+0x1c ->[0], 0x31821a..0x31821e). prepareCharacterBodies makes them in
    // that order; a query without them, or with the body's group not their index + 1, has no retail counterpart.
    const auto* attributes = playerPhysicAttributesController();
    if (!attributes)
        throw std::logic_error("OG-615: Character::CheckDestination 0x2f2135 before the player's PhysicAttributes "
                               "(PlayerTest +0x1c).");
    if (body->groupIndex() != attributes->groupIndex())
        throw std::logic_error("OG-615: Character::CheckDestination 0x2f2135 with the player's body group not bound to "
                               "its PhysicAttributes index + 1.");
    // Character +0x5c destination (PlayerTest +0x60), GetPosition = the pose (Z included).
    playerDestinationReachable = body->checkDestination(player->position, playerDestination, playerAdjustedDestination);
}

void CityPlayback::prepareCharacterBodies(const CityOpening& opening, const CityTerrain& terrain, bool create)
{
    if (!create && !characterBodies) return;
    if (!terrain.heightmap || !player) {
        characterBodies.reset();
        return;
    }
    if (!characterBodies || characterBodies->context != terrain.heightmap) {
        characterBodies.reset();
        characterBodies = std::make_shared<CityCharacterBodies>();
        characterBodies->context = terrain.heightmap;
    }
    auto& bodies = *characterBodies;
    bodies.playback = this;
    bodies.opening = &opening;
    bodies.terrain = &terrain;
    auto& context = *terrain.heightmap;
    auto& world = context.vehicleWorld();
    const auto make = [&](const std::string& key, bool isPlayer, bool payphone, const CityPlayerPose& pose) {
        auto e = std::make_unique<CityCharacterBodies::Entry>();
        e->owner = &bodies;
        e->name = key;
        e->player = isPlayer;
        e->payphone = payphone;
        // GS3DStuff::load's CreateStaticBodies precede every Character body in the original's world.
        world.createStaticBodies(context.physicAttributesWorld(), terrain.staticBodies);
        e->body = std::make_unique<CityCharacterBody>(world, context.physicAttributesWorld(), context.heightTerrain(),
                                                      isPlayer, pose.position,
                                                      isPlayer ? playerPhysicAttributesController() : nullptr);
        e->synced = std::array<float, 2>{pose.position[0], pose.position[1]};
        e->body->bind(e.get());
        if (!isPlayer) e->body->bindJump(nullptr); // OG-644: initPhysic's own PhysicAttributes; readBack composes it
        return e;
    };
    // PlayerTest's body: PlayerTest(b2World*) 0x303701 (the player's whole session). OG-615: the constructor allocates
    // the player's PhysicAttributes first (0x3038ba..0x3038c8: `new PhysicAttributes(1, NULL)`, stored at +0x1c), then
    // creates the body (0x303900) whose circle takes the group [+0x1c]->[0] + 1 (0x303960..0x303966), so PlayerTest::
    // Update's CheckDestination (canGoToPoint's +0x1c ->[0] read, 0x31821a) always has the index. PhysicAttributes::Init
    // (initTeleportedPlayerPhysics) later initialises the same PhysicAttributes.
    if (!bodies.player) {
        if (!playerPhysicAttributes || playerPhysicAttributes->context != terrain.heightmap)
            playerPhysicAttributes = std::make_shared<CityPlayerPhysicAttributes>(terrain.heightmap);
        bodies.player = make("Player", true, false, *player);
    }
    auto& self = *bodies.player->body;
    if (const auto* attributes = playerPhysicAttributesController())
        self.setGroupIndex(static_cast<std::int16_t>(attributes->groupIndex()));
    // OG-644: SetCurrentJumpShape 0x31ccf1 writes the PhysicAttributes at PlayerTest +0x1c.
    if (playerPhysicAttributes && playerPhysicAttributes->context == terrain.heightmap &&
        bodies.player->attributes != playerPhysicAttributes) {
        self.bindJump(&playerPhysicAttributes->jump);
        bodies.player->attributes = playerPhysicAttributes;
    }
    const bool removed = cityCharacterCollisionsRemoved(*this);
    if (removed && !self.collisionsRemoved()) {
        self.removeCollisions();
    } else if (!removed && self.collisionsRemoved()) {
        self.resetCollisions();
        bodies.player->synced.reset(); // positionAtDoor / the exit's SetXForm: the pose it left the car at
        bodies.player->sync();
    }
    // The fight NPCs: Character::initPhysic 0x2f4465 at the Enable (NPC::init 0x2fdaad), Character::cleanPhysic
    // 0x2f2fe1 at the disable (Character::clean) or NPC::Update's dead release (0x2fffe0..0x30001a). Deviation: CityRender
    // stops a dead fight NPC's clock at its death (no NPC::Update after health 0), so the release is at the death, not
    // after the death clip (animation -1).
    std::set<std::string> wanted;
    const auto want = [&](const std::string& key, bool payphone, const CityPlayerPose& pose, int32_t health) {
        if (bodies.released.count(key)) return;
        if (health <= 0) {
            bodies.npcs.erase(key);
            bodies.released.insert(key);
            return;
        }
        wanted.insert(key);
        if (!bodies.npcs.count(key)) bodies.npcs[key] = make(key, false, payphone, pose);
    };
    if (payphonePursuer && payphoneAttack && payphoneAttack->target == "Player" && meleeActorNamed(opening, payphoneAttack->attacker))
        want("payphone:" + payphoneAttack->attacker, true, *payphonePursuer, payphoneOpponentHealth);
    for (const auto& [name, opponent] : locoOpponents)
        if (!opponent.disabled && meleeActorNamed(opening, name)) want(name, false, opponent.pose, opponent.health);
    for (auto it = bodies.npcs.begin(); it != bodies.npcs.end();)
        it = wanted.count(it->first) ? std::next(it) : bodies.npcs.erase(it);
    // A Character enabled again after its disable is a new initPhysic (released only by death).
}

std::optional<std::uint64_t> CityPlayback::characterWorldFrames(const CityTerrain& terrain) const
{
    if (!characterBodies || !terrain.heightmap || characterBodies->context != terrain.heightmap) return std::nullopt;
    return terrain.heightmap->vehicleWorld().frames();
}

CityVehicleCallees CityPlayback::worldCallees()
{
    CityVehicleCallees callees;
    callees.random48 = random48;
    // OG-441: irr::os::Randomizer (the application's one), which a pursuing AI car's _processAIFlags draws.
    callees.randomizer = &retailApplicationRandomizer();
    callees.audio = audio;
    // Vehicle::Update's death water / the explosion effects: PlayerTest::GetPlayer()->health = 0 (the driver; the
    // Vehicle calls it only for the player's car), as OG-426's Vehicle::explode does for the playback car.
    callees.killPlayer = [this] { playerHealth = 0; };
    callees.raisePlayerEvent = playerEvent; // OG-435: ContactListener::Add's EvPlayer 4 (empty: throws when reached)
    callees.playerVehicleHidden = playerVehicleHidden; // OG-484: PlayerTest::getVehicle 0x301231's cinematic NULL
    callees.blockingCommandsSkipped = blockingCommandsSkipped; // OG-541 review: ScriptManager +0x14
    // OG-509: a world car's own explode (its Vehicle::Update dead timer).
    callees.applyExplosionDamage = worldCarExplosionDamage;
    callees.explosionPreflight = worldCarExplosionPreflight;
    callees.drawExplosion = drawExplosion;
    return callees;
}

bool CityPlayback::stepCharacterWorld(const CityOpening& opening, const CityTerrain& terrain, double deltaMs,
                                      std::optional<std::uint64_t> before)
{
    if (!before || !characterBodies || !player) return false;
    auto& context = *terrain.heightmap;
    auto& world = context.vehicleWorld();
    if (world.frames() != *before) return false; // a car's advance ran the frame's physics
    prepareCharacterBodies(opening, terrain);
    if (!characterBodyCount()) return false; // no Character body (yet) in this world: no frame of its own
    CityVehicleStatistics statistics;
    const auto callees = worldCallees();
    // As an AI car's own world frame (advanceCityAiVehicleWorld): the session's AIManager with this playback.
    bindAiWorld(terrain);
    AiScope scope(*this, opening, terrain);
    // GS3DStuff::update's updateVisibility centres the static bodies on the camera's player (CityRender: the pose).
    world.stepCharacters(deltaMs, callees, statistics, player->position);
    // OG-509: a world car's death water or explode (AchievementManager::recordDestroyedVehicle 0x345ae5) in this frame.
    destroyedVehicles += statistics.destroyedVehicles;
    ++characterWorldSteps;
    return true;
}

std::size_t CityPlayback::characterBodyCount() const
{
    if (!characterBodies) return 0;
    return (characterBodies->player ? 1u : 0u) + characterBodies->npcs.size();
}

CityCharacterBody* CityPlayback::characterBody(std::string_view key)
{
    auto* e = characterBodies ? characterBodies->find(std::string(key)) : nullptr;
    return e && e->body && e->body->alive() ? e->body.get() : nullptr;
}

// ---------------------------------------------------------------- OG-442: the SpawnPoint pedestrians' bodies
CityPedestrianNpc CityPedestrianNpc::spawned(const CityActor& actor, uint8_t metatype)
{
    if (!actor.npcRecord)
        throw std::logic_error("OG-442: SpawnPoint pedestrian metatype " + actor.name + " without its NPC record (NPC::Load).");
    CityPedestrianNpc npc;
    npc.actor = &actor;
    npc.metatype = metatype;
    // LevelObject::Load's +4 (objectFields[0]); Character::OnSpawn 0x2f2bb5 +4 |= 2, LevelObject::OnSpawn 0x317819
    // +4 |= 0x81, Character::init 0x2f1715 +4 &= ~0x10.
    npc.melee.flags4 = (actor.npcRecord->flags4 | 0x83u) & ~0x10u;
    npc.health = actor.npcRecord->fields[6]; // Character::init: +0xdc = getMaxHealth (+0xd8, NPC::Load's record +0x60)
    return npc;
}

void CityPlayback::spawnPedestrianBody(const CityOpening& opening, const CityTerrain& terrain, size_t slot)
{
    if (!pedestrian) throw std::logic_error("OG-442: a SpawnPoint pedestrian's spawn without the renderer's SpawnPoint slots.");
    const auto resolved = pedestrian(slot);
    if (!resolved.pose || !resolved.npc) throw std::logic_error("OG-442: initPhysic of an empty SpawnPoint slot.");
    // NPC::init's initPhysic needs LevelObject +4 bit 0 or 0x80 (0x2fdac2..0x2fdace): OnSpawn set both.
    if (!(resolved.npc->melee.flags4 & 0x81u)) return;
    // PlayerTest's body exists from the world load (PlayerTest(b2World*) 0x303701), before any SpawnPoint spawn.
    prepareCharacterBodies(opening, terrain);
    if (!characterBodies) return; // no vehicle world (no retail heightmap) or no player: no body
    auto& bodies = *characterBodies;
    if (bodies.pedestrians.count(slot))
        throw std::logic_error("OG-442: SpawnPoint slot " + std::to_string(slot) + " spawned again before its despawn.");
    auto& context = *terrain.heightmap;
    auto& world = context.vehicleWorld();
    auto e = std::make_unique<CityCharacterBodies::Entry>();
    e->owner = &bodies;
    e->name = "pedestrian:" + std::to_string(slot);
    e->pedestrian = slot;
    world.createStaticBodies(context.physicAttributesWorld(), terrain.staticBodies);
    // Character::initPhysic 0x2f4465: the NPC's circle (category 4) at its position; NPC::init passes no
    // PhysicAttributes controller of its own (the SpawnPoint's PhysicAttributes::Init 0x3200f9 is the pose's).
    e->body = std::make_unique<CityCharacterBody>(world, context.physicAttributesWorld(), context.heightTerrain(), false,
                                                  resolved.pose->position, nullptr);
    e->synced = std::array<float, 2>{resolved.pose->position[0], resolved.pose->position[1]};
    e->body->bind(e.get());
    e->body->bindJump(nullptr); // OG-644: initPhysic's own PhysicAttributes; readBack composes it
    bodies.pedestrians.emplace(slot, std::move(e));
    resolved.npc->physic = true;
    ++pedestrianBodySpawns;
}

void cityPedestrianAiRemove(CityPlayback& playback, size_t slot); // OG-501 (after CityPedestrianAi)
bool cityPedestrianControlled(const CityPlayback& playback, size_t slot); // OG-524 (after CityPedestrianAi)

void CityPlayback::releasePedestrianBody(size_t slot)
{
    // OG-524: NPC::OnDespawn 0x2fee69 (0x2fee96..0x2fef3e): with +356 0x200 (NPC::_detect's target in sight) it raises EvNPC
    // {16, 19, the NPC} through the application EventManager (the WantedLevelManager takes a cop's 19 off +72, its
    // controller sees the loss) and clears 0x200, before Character::OnDespawn's clean (the removeAI below). Only an
    // attacking controller's _detect sets 0x200 on a pedestrian.
    if (characterBodies)
        if (const auto found = characterBodies->pedestrians.find(slot); found != characterBodies->pedestrians.end())
            if (auto* npc = pedestrian ? pedestrian(slot).npc : nullptr; npc && (npc->melee.flags356 & 0x200u)) {
                cityPedestrianRaise(*found->second, 19);
                npc->melee.flags356 &= ~0x200u;
            }
    cityPedestrianAiRemove(*this, slot); // OG-501: NPC::OnDespawn's EvNPCDespawn / NPC::clean's removeAI first
    if (characterBodies) characterBodies->pedestrians.erase(slot);
}

CityCharacterBody* CityPlayback::pedestrianBodyUpdate(size_t slot)
{
    if (!characterBodies) return nullptr;
    const auto found = characterBodies->pedestrians.find(slot);
    if (found == characterBodies->pedestrians.end()) {
        if (pedestrian && pedestrian(slot).npc && pedestrian(slot).npc->physic)
            throw std::logic_error("OG-442: the NPC::Update of SpawnPoint pedestrian " + std::to_string(slot) +
                                   ", whose body (initPhysic at its spawn) is gone before its despawn.");
        return nullptr;
    }
    auto& e = *found->second;
    if (!e.body || !e.body->alive()) return nullptr; // OG-489: NPC::Update's dead release (Character +0xb4 = 0)
    auto& npc = cityPedestrianNeed(e, "NPC::Update");
    e.updated = true;
    e.sync();
    e.readBack();
    if (npc.health > 0) e.body->zeroNpcVelocity();
    return e.body.get();
}

namespace {
void cityCrewSetVehicleNull(CityPedestrianNpc& npc); // OG-621 (with the crew, below)
}

CityPlayback::PedestrianUpdate CityPlayback::updatePedestrian(const CityOpening& opening, const CityTerrain& terrain,
                                                             size_t slot, int32_t elapsed)
{
    if (!pedestrian) throw std::logic_error("OG-489: a SpawnPoint pedestrian's NPC::Update without the renderer's slots.");
    const auto resolved = pedestrian(slot);
    if (!resolved.pose || !resolved.npc) throw std::logic_error("OG-489: the NPC::Update of an empty SpawnPoint slot.");
    auto& npc = *resolved.npc;
    auto& melee = npc.melee;
    PedestrianUpdate result;
    // The body part (OG-442): Character::SetPosition of a moved pose, NPC::UpdateSceneNode's read back and, alive, the
    // velocity reset (0x2ffef4..0x2ffefc).
    result.body = pedestrianBodyUpdate(slot);
    if (result.body && cityOg696ReportDrawnAway()) {
        const auto at = result.body->positionCm();
        cityReportAway("pedestrian " + std::to_string(slot), "his pose", resolved.pose->position, {at[0], at[1], 0});
    }
    CityCharacterBodies::Entry* entry = nullptr;
    if (characterBodies)
        if (const auto found = characterBodies->pedestrians.find(slot); found != characterBodies->pedestrians.end())
            entry = found->second.get();
    if (!entry) {
        // No body (no vehicle world, or no player at the spawn): no car and no shot reaches the pedestrian, so its NPC
        // words are still NPC::init's and NPC::Update's AI part (the stand-in walk) runs.
        if (npc.health <= 0 || melee.flags356 || melee.clock.animation != -1 || melee.lastAnimation != -1)
            throw std::logic_error("OG-489: a SpawnPoint pedestrian without a body whose NPC words left NPC::init's.");
        result.walk = true;
        return result;
    }
    // NPC::Update's +356 0x100000 (tagForKill 0x30001e) needs a script, which no SpawnPoint pedestrian has on CityRender's
    // path. OG-595: 0x2000 (NPC::goToVehicle) is a controller's too. OG-524: 0x40 (the attack branch, 0x2ffe80 /
    // 0x300206) and 0x80 (_detect, 0x2ffee4) come from an AIManager controller (CopController, CivAgressiveController:
    // NPC::attackTarget(LevelObject*), SetTarget's callers); a pedestrian without one never has them.
    const bool controlled = cityPedestrianControlled(*this, slot);
    if ((melee.flags356 & 0x100000u) || (!controlled && (melee.flags356 & (0x2000u | 0x40u | 0x80u))))
        throw std::logic_error("OG-489: NPC::Update of a SpawnPoint pedestrian whose +356 has a controller's bits.");
    const auto body = cityPedestrianBody(*entry, "NPC::Update");
    if (melee.flags356 & 0x2800u) { // OG-595: 0x2ffe34 (the seated target left his car) and CheckDestination
        auto n = cityPedestrianMelee(*entry, body);
        cityNpcBeforeUpdate(n);
    }
    // Character::isDown 0x2f1581: -1 (after a clip) or 162.
    const auto isDown = [&] {
        return (melee.clock.animation == -1 && melee.lastAnimation != -1) || melee.clock.animation == 162;
    };
    // Character::Update 0x2f405d (0x2ffeac): health 0 without +236 0x4000 or 0x2000: vt die(true) (NPC::die 0x2ff01d).
    // Its PhysicAttributes death-water test (MATERIAL_TYPE_DEATH_WATER) is the walk's: a pedestrian's ground triangle
    // stays on the walkable navigation (CityPedestrianWalk), not ported here (VEHICLE.md "OG-489").
    if (!(melee.movementFlags & 0x4000u) && !(melee.movementFlags & 0x2000u) && npc.health <= 0) {
        auto n = cityPedestrianMelee(*entry, body);
        retailNpcDie(n.context(), true);
    }
    // OG-689: Character::Update's tail 0x2f40e6..0x2f4164: with Character +256 (getOutOfVehicle's) once the current clip is
    // none of the exit clips 15, 13, 16, 14: +236 &= ~0x400, resetCollisions, setVehicle(NULL), +256 = 0. An officer killed
    // during his exit clip: Character::die's 175 waits as the next clip (Character::setAnimation 0x2f1ee8: neither clip can
    // be interrupted) and follows the exit clip in place of exitVehicle. +236 bit 0x10000 stays until the next spawn's
    // Character::init, and the car stays immobilized (only exitVehicle mobilizes it).
    if (npc.word256 && (melee.clock.animation < 13 || melee.clock.animation > 16)) {
        melee.movementFlags &= 0xfffffbffu;
        if (entry->body && entry->body->alive()) entry->body->resetCollisions(); // 0x2f3096: only with +180
        cityCrewSetVehicleNull(npc);
        npc.word256 = false;
        ++crewExitsReplaced;
    }
    // OG-524: NPC::Update step 6 (0x2ffee4, NPC.md; updateMeleeNpc's order): alive, NPC::_detect 0x2ff181 when +356 has 0x80
    // (CopController's EvWantedLevelChanged / state 8 and its EvNPC 5 pursue): its target in sight within NPC +388 raises
    // EvNPC 18 (+356 |= 0x200; the WantedLevelManager counts a cop's 18 / 19 into +72), a lost one EvNPC 19.
    if (npc.health > 0 && (melee.flags356 & 0x80u)) {
        auto n = cityPedestrianMelee(*entry, body);
        meleeDetect(n);
        ++pedestrianDetects;
    }
    if (npc.health > 0) {
        // 0x2fff04: down with health (OG-487: cityNpcDownUpdate, the fight NPCs' too).
        if (isDown())
            cityNpcDownUpdate(body, entry->body.get(), resolved.pose->position, elapsed, cityPedestrianRecord(npc).fields[6],
                              [&](std::int32_t damage, RetailVehicle& car) {
                                  cityPedestrianApplyDamage(*entry, npc, damage, car);
                                  ++pedestrianUnderCarDamage;
                              });
    } else if (entry->body && melee.clock.animation == -1) {
        // 0x2fffe0: dead, a body and isCurrentAnimation(-1): delete the user data, DestroyBody (Character::cleanPhysic's
        // order), Character +0xb4 = 0. The entry stays: the pedestrian is the AIManager's subject until its despawn.
        entry->body.reset();
        npc.physic = false;
        result.body = nullptr;
        ++pedestrianBodyReleases;
    }
    // 0x2fff0c: a clip: Character::updateAnimation, NPC::switchAnim 0x2fd995 at its last frame (Character::switchAnim, then
    // 83..85 with +356 0x40 goToCombatIdle or with 4 the idle, 96 the idle); +4 bit 1 clear returns (a SpawnPoint
    // pedestrian is shown: OnSpawn's +4 |= 2).
    if (melee.clock.animation != -1) {
        const bool last = cityNpcUpdateAnimation(body, terrain, entry->body.get(), elapsed, cityPedestrianClip(npc).first != nullptr);
        if (last) {
            auto n = cityPedestrianMelee(*entry, body);
            const auto cc = n.context().characterContext();
            const bool getUp = melee.clock.animation == 164;
            retailCharacterSwitchAnimation(cc);
            if (getUp) ++pedestrianGetUps;
            const auto a = melee.clock.animation;
            if (a == 83 || a == 84 || a == 85) {
                if (melee.flags356 & 0x40u) retailCharacterGoToCombatIdle(cc);
                else if (melee.flags356 & 4u) n.combatSetAnimation(n.combatSpecificAnimation(165), 1.f, true, false, false);
            } else if (a == 96) {
                n.combatSetAnimation(n.combatSpecificAnimation(165), 1.f, true, false, false);
            }
        }
        if (!(melee.flags4 & 2u)) return result;
    }
    // 0x2fff34 / 0x3007f4: unnamed (+0x1c NULL: every pooled NPC), dead and down: +420 += elapsed, alpha =
    // int(+420 / 3000.0f * -255.0f + 255.0f) clamped to 0..255; below 255 SetMaterialType(25) and SetAlpha(alpha), and at 0
    // GS3DStuff::forceDespawn 0x2db721 (GameObjectManager::despawn 0x316579), then return.
    if (npc.health <= 0 && isDown()) {
        npc.cleanTimer += elapsed;
        std::int32_t alpha = static_cast<std::int32_t>(static_cast<float>(npc.cleanTimer) / 3000.f * -255.f + 255.f);
        if (alpha < 0) alpha = 0;
        if (alpha > 255) alpha = 255;
        if (alpha < 255) {
            npc.fadeAlpha = static_cast<uint8_t>(alpha);
            if (alpha == 0) {
                ++pedestrianFades;
                result.despawn = true;
                return result;
            }
        }
    }
    // 0x2fff40 / 0x300428: down: NPC::UpdateSceneNode (the read back above), +196 set: +448 = 0; return (no AI part).
    if (isDown()) {
        if (entry->body && entry->body->hitByVehicle()) melee.downMs = 0;
        return result;
    }
    // The AI part (0x300206: +356 0x400 skips it until switchCombatAnimation's 164 end clears it, EvNPC 21). The stand-in
    // walk takes it alive, and not while a clip of NPC::Update's own is in progress (cityPedestrianClip: the controller's
    // walk clip replaced by it).
    if (npc.health > 0) {
        // OG-524: the attack branch's test (0x300206..0x30021e, updateMeleeNpc's): +356 0x40 without 0x800 / 0x2000 and
        // Character +236 without 0x30000. Its NPC::attackTarget() 0x2ff5d1 runs its own run to the target (runToTarget:
        // +236 mode 4) and takes precedence over the movement branch.
        const bool attack =
            (melee.flags356 & 0x840u) == 0x40u && !(melee.movementFlags & 0x30000u) && !(melee.flags356 & 0x2000u);
        // OG-501: a run of the pedestrian's own: its controller's NPC::flee 0x2fea79 (CivPassiveController::switchState(5))
        // ran Character::runToLocation 0x2f3fa5 (+236 mode 4, the run clip). Character::updateAnimation's root motion
        // (cityNpcUpdateAnimation above), then, without +356 0x400, the movement branch (cityNpcMovementBranch: flee's +356 2 until
        // the arrival; flee's 0x400000 skips NPC::Stop, so the run clip and its root motion go on after the EvNPC 1).
        // OG-524: likewise the attack branch of a controller's NPC::attackTarget (the run, combat idle and attack clips:
        // the walk / run clip moves the pose, updateMeleeNpc's pose.walking) and CopController state 10's
        // NPC::runToLocation (its arrival: NPC::Stop, EvNPC 1, state 2).
        // OG-595: and the way to a car door (+356 0x2800; at a walk after an arrival at a moving car).
        const bool approach = (melee.flags356 & 0x2800u) != 0;
        if ((melee.movementFlags & 0xffu) == 4u || (controlled && attack) || approach) {
            auto n = cityPedestrianMelee(*entry, body);
            const auto run = n.combatSpecificAnimation(188);
            resolved.pose->walking = melee.clock.animation == run ||
                                     ((attack || approach) && melee.clock.animation == n.combatSpecificAnimation(202));
            if (approach) cityNpcReapproachVehicle(n); // 0x300178
            if (!(melee.flags356 & 0x400u)) {
                if (attack) {
                    // 0x300210..0x300226: NPC::triggerCombatSFX(record +12) unless +452, then NPC::attackTarget() 0x2ff5d1.
                    if (!melee.attackState452) {
                        RetailAiGlobals globals{combatSfxTimer};
                        MeleeSfxHost sfx(n);
                        retailNpcTriggerCombatSFX(globals, sfx, cityPedestrianRecord(npc).fields[3]);
                        combatSfxTimer = globals.combatSfxTimer;
                    }
                    retailNpcAttackCurrentTarget(n.context());
                    ++pedestrianAttackFrames;
                } else if ((melee.flags356 & 3u) && cityNpcMovementBranch(n, body)) {
                    if (controlled && !(melee.flags356 & 4u)) ++pedestrianRunArrivals;
                    else ++pedestrianFleeArrivals;
                }
            }
        } else if (controlled && !(melee.flags356 & 0x400u) && !attack && !(melee.flags356 & 3u) &&
                   (melee.flags356 & 8u)) {
            // OG-524: the wait branch (0x30022a, updateMeleeNpc's): NPC::wait 0x2fd735's 8 (CopController state 2): the
            // body's velocity zeroed (0x30023c), +352 += elapsed, and once +352 / 1000 exceeds the +348 seconds, EvNPC 5
            // (0x300280; CopController 2 -> 1) and +356 &= ~8.
            auto n = cityPedestrianMelee(*entry, body);
            if (entry->body) entry->body->setLinearVelocity(0.0f, 0.0f);
            melee.waitElapsed += elapsed;
            if (melee.waitElapsed / 1000 > melee.waitDuration) {
                n.raiseNpcEvent(5, n.combatSelf());
                melee.flags356 &= ~8u;
                ++pedestrianWaitEnds;
            }
        }
        // 0x30029a (after the AI part, or directly with +356 0x400): +356 & 4 (NPC::flee's) with the current clip
        // getSpecificAnimation(165) (a shot's flinch end during the flee selects it, NPC::switchAnim 0x2fd995):
        // +356 |= 0x8000, NPC::goToNextPoint(false) (0x3002c8).
        if (melee.flags356 & 4u) {
            auto n = cityPedestrianMelee(*entry, body);
            if (melee.clock.animation == n.combatSpecificAnimation(165)) {
                melee.flags356 |= 0x8000u;
                cityPedestrianGoToNextPoint(npc);
            }
        }
    }
    // OG-537: a crew pedestrian in its car (Character +188) has no walk of its own until exitVehicle.
    result.walk = npc.health > 0 && !(melee.flags356 & 0x400u) && !cityPedestrianClip(npc).first && !npc.inVehicle;
    return result;
}

std::pair<const CityAnimationClip*, double> cityPedestrianClip(const CityPedestrianNpc& npc)
{
    if (!npc.actor) return {nullptr, 0};
    const auto& melee = npc.melee;
    const auto shown = cityMeleeClip(*npc.actor, melee);
    if (!shown.first) return {nullptr, 0};
    // OG-537: a crew pedestrian seated (+236 0x400) or getting out (0x10000): the clock's car clip (the seated idle, the
    // exit), never the stand-in's walk.
    if (melee.movementFlags & 0x10400u) return shown;
    // Down (-1 after a clip, 162), dead, or hit by a car: the clock's clip (held at its end while down).
    const bool down = (melee.clock.animation == -1 && melee.lastAnimation != -1) || melee.clock.animation == 162;
    if (down || npc.health <= 0 || (melee.flags356 & 0x400u)) return shown;
    // OG-501: a run of its own (NPC::flee's Character::runToLocation: +236 mode 4) until its goToNextPoint: the clock's clip
    // (the run, or a reaction clip or the idle during it), not the stand-in's walk.
    if ((melee.movementFlags & 0xffu) == 4u) return shown;
    // OG-524: an attacking controller's NPC::Update branches (the attack branch's +356 0x40, CopController state 10's run
    // +356 1 / 2 and state 2's wait +356 8): the clock's clip (combat idle, punches, the gun's ready / shoot / idle, NPC::wait's
    // idle), not the stand-in's walk.
    if (melee.flags356 & (0x40u | 8u | 3u | 0x2800u)) return shown;
    // Alive and up: a reaction clip (a shot's flinch 84 / 85, a death clip) until its end; the idle 36 / 42 that the
    // 164 end selects and a finished clip leave the stand-in's walk and idle.
    switch (melee.clock.animation) {
    case 17: case 18: case 19: case 20: case 21: case 84: case 85: case 86: case 164: case 175:
    case 22: case 23: case 26: case 27: case 28: case 29: // OG-595: the car door and the pull-out
        return shown.second < shown.first->durationMs ? shown : std::pair<const CityAnimationClip*, double>{nullptr, 0};
    default: return {nullptr, 0};
    }
}

std::size_t CityPlayback::pedestrianBodyCount() const
{
    return characterBodies ? characterBodies->pedestrians.size() : 0;
}

std::vector<CityPlayback::ExplosionShape> CityPlayback::explosionShapes(const CityTerrain& terrain, float lowerX,
                                                                        float lowerY, float upperX, float upperY) const
{
    if (!terrain.heightmap)
        throw std::logic_error("OG-427: Explosion::applyExplosionDamage's b2World::Query without the terrain's "
                               "PhysicAttributes::s_world.");
    auto& context = *terrain.heightmap;
    auto& world = context.vehicleWorld();
    // The owner of each returned shape as its token (NULL: no PhysicsBodyData or no owner, skipped at 0x32f80a).
    const auto owners = retailExplosionQueryOwners(
        context.physicAttributesWorld(), lowerX, lowerY, upperX, upperY, [](const RetailPhysicsOwnerState& owner) {
            return reinterpret_cast<RetailEffectObject>(const_cast<RetailPhysicsOwnerState*>(&owner));
        });
    const auto bodyOf = [](const CityCharacterBodies::Entry* e, const RetailPhysicsOwnerState* owner) {
        return e && e->body && e->body->alive() && &e->body->owner() == owner;
    };
    std::vector<ExplosionShape> out;
    for (const auto token : owners) {
        if (!token) continue;
        const auto* owner = reinterpret_cast<const RetailPhysicsOwnerState*>(token);
        ExplosionShape shape;
        if (auto* vehicle = world.vehicleOfOwner(*owner)) {
            shape.vehicle = vehicle;
            out.push_back(shape);
            continue;
        }
        bool found = false;
        if (characterBodies && characterBodies->context == terrain.heightmap) {
            auto& bodies = *characterBodies;
            if (bodyOf(bodies.player.get(), owner)) found = shape.character = true;
            for (const auto& [name, e] : bodies.npcs)
                if (!found && bodyOf(e.get(), owner)) found = shape.character = true;
            for (const auto& [slot, e] : bodies.pedestrians)
                if (!found && bodyOf(e.get(), owner)) {
                    shape.pedestrian = slot;
                    found = true;
                }
        }
        if (!found)
            throw std::logic_error("OG-427: Explosion::applyExplosionDamage 0x32f769's b2World::Query returned a shape "
                                   "whose owner is no CityRender LevelObject of the world.");
        out.push_back(shape);
    }
    return out;
}

void CityPlayback::pedestrianNotifyAttacked(size_t slot)
{
    if (!characterBodies) throw std::logic_error("OG-427: NPC::notifyAttacked of a pedestrian without the playback's bodies.");
    const auto found = characterBodies->pedestrians.find(slot);
    if (found == characterBodies->pedestrians.end())
        throw std::logic_error("OG-427: NPC::notifyAttacked of SpawnPoint slot " + std::to_string(slot) +
                               ", which holds no pedestrian body entry.");
    // NPC::notifyAttacked 0x2fed45: a NULL source skips SetTarget (cmp r1, #0; beq 0x2fed5a), then EvNPC 9.
    cityPedestrianRaise(*found->second, 9);
}

void CityPlayback::appendExplosionWorldVictims(const CityTerrain& terrain, const RetailVehicle* source,
                                               std::vector<RetailCityExplosionVictim>& victims,
                                               const std::function<std::string(const RetailVehicle&)>& vehicleName)
{
    using Victim = RetailCityExplosionVictim;
    if (!terrain.heightmap) return;
    // OG-668: the renderer listed the fight NPCs at their places on the ground; vt+0x30 GetPosition (0x32f85e..0x32f864)
    // is the scene node, +156 higher. The player's own entry is still at the ground (COMBAT.md "OG-668", open).
    for (auto& v : victims) {
        if (v.kind != Victim::Kind::npc) continue;
        if (const auto opponent = locoOpponents.find(v.name); opponent != locoOpponents.end())
            v.position[2] += opponent->second.melee.rootHeight156;
        else if (payphoneAttack && payphoneAttack->attacker == v.name) v.position[2] += payphoneMelee.rootHeight156;
    }
    // The SpawnPoint pedestrians with a live body (OG-442: NPC::init's initPhysic at the spawn, until NPC::Update's dead
    // release or the despawn's cleanPhysic): NPC::applyDamage 0x2fed91 on the renderer's NPC words.
    if (characterBodies && characterBodies->context == terrain.heightmap) {
        for (const auto& [slot, e] : characterBodies->pedestrians) {
            if (!e->body || !e->body->alive()) continue;
            if (!pedestrian) throw std::logic_error("OG-427: a pedestrian body without the renderer's SpawnPoint slots.");
            const auto resolved = pedestrian(slot);
            if (!resolved.pose || !resolved.npc)
                throw std::logic_error("OG-427: a pedestrian body in an empty SpawnPoint slot.");
            auto& npc = *resolved.npc;
            Victim v;
            v.kind = Victim::Kind::pedestrian;
            v.name = "SpawnPoint pedestrian " + std::to_string(slot);
            // vt+0x30 NPC::GetPosition (0x32f85e..0x32f864): the scene node, +156 above the ground, or the car (OG-668).
            v.position = resolved.pose->position;
            if (const auto body = cityPedestrianMeleeBody(*this, *e)) v.position = MeleeNpc::nodePosition(*this, *body);
            v.worldBody = true;
            v.identity = &npc;
            v.health = &npc.health; // Character +0xdc, unclamped (its NPC::Update reads dead at <= 0)
            v.flags4 = npc.melee.flags4;
            v.flags240 = npc.melee.movementFlags;
            if (v.flags240 & 0x10000u) { // OG-689: a police car's crew during its exit clip (0x32f8fe..0x32f93c)
                v.inVehicle.flags4 = &npc.melee.flags4;
                // The scene node with everything under it (the blood puddle of its later Character::die too).
                v.inVehicle.setSceneVisible = [&npc](bool visible) { npc.hidden = !visible; };
                v.inVehicle.setShadowVisible = [&npc](bool visible) { npc.melee.shadowHidden = !visible; };
                // Lock +4 as npcCharacterDie reads and clears it (CityRender's lock takes only fight NPCs' names).
                v.inVehicle.lockTarget = [this, name = e->name] {
                    return locoLockTarget && *locoLockTarget == name && lockTargetDied != locoLockTarget;
                };
                v.inVehicle.clearLockTarget = [this, name = e->name] { lockTargetDied = name; };
            }
            v.npcCategory = cityPedestrianRecord(npc).fields[0]; // NPC +428
            v.notifyAttacked = [this, slot = slot] { pedestrianNotifyAttacked(slot); };
            victims.push_back(std::move(v));
        }
    }
    // Every Vehicle of the world but the source: its hull, caps and collision bodies (Vehicle::CreateBody 0x30fac9).
    for (auto* car : terrain.heightmap->vehicleWorld().vehicleList()) {
        if (car == source) continue; // 0x32f80e: the source's own shapes
        Victim v;
        v.kind = Victim::Kind::vehicle;
        v.name = vehicleName ? vehicleName(*car) : std::string();
        if (v.name.empty()) v.name = "a CityRender Vehicle";
        const auto position = car->getPosition(); // Vehicle vt+0x30 GetPosition (LevelObject::GetPosition 0x31684d)
        v.position = {position[0], position[1], position[2]};
        v.worldBody = true;
        v.identity = car;
        // vt+0x84 Vehicle::applyDamage 0x30a2e1 (RetailVehicle::applyDamage: +4 bit 2 or the player driving, then
        // health -= amount; the traffic, the rival and the Cooper read their health back from their Vehicle).
        v.vehicleApplyDamage = [car](std::int32_t amount) { car->applyDamage(amount); };
        victims.push_back(std::move(v));
    }
}

RetailCityExplosionWorldQuery CityPlayback::explosionWorldQuery(const CityTerrain& terrain, const RetailVehicle* source,
                                                                const std::vector<RetailCityExplosionVictim>& victims)
{
    return [this, &terrain, source, &victims](float lowerX, float lowerY, float upperX, float upperY) {
        std::vector<std::size_t> out;
        for (const auto& shape : explosionShapes(terrain, lowerX, lowerY, upperX, upperY)) {
            if (shape.character) continue;                         // the scratch query's Characters
            if (shape.vehicle && shape.vehicle == source) continue; // 0x32f80e
            // The victim's identity: the Vehicle, or the pedestrian's NPC words in its SpawnPoint slot.
            const void* identity = shape.vehicle;
            if (shape.pedestrian) identity = pedestrian ? pedestrian(*shape.pedestrian).npc : nullptr;
            std::optional<std::size_t> found;
            for (std::size_t i = 0; i < victims.size() && identity && !found; ++i)
                if (victims[i].worldBody && victims[i].identity == identity) found = i;
            if (!found)
                throw std::logic_error(std::string("OG-427: Explosion::applyExplosionDamage's b2World::Query returned a ") +
                                       (shape.pedestrian ? "pedestrian" : "Vehicle") + " shape without its victim.");
            out.push_back(*found);
        }
        return out;
    };
}

std::optional<std::int32_t> CityPlayback::pedestrianNpcCategory(const RetailLevelObject* subject) const
{
    if (!characterBodies) return std::nullopt;
    for (const auto& [slot, e] : characterBodies->pedestrians) {
        if (!pedestrian || !pedestrian(slot).npc) continue; // an empty slot's entry is no subject
        if (cityPedestrianToken(*e) == subject) return cityPedestrianRecord(cityPedestrianNeed(*e, "EvNPC +428")).fields[0];
    }
    return std::nullopt;
}

// The MeleeNpc token of an AIManager object: the player's object or his car is the player's token (NULL without a
// player), and back (CityFightAi, OG-524's CityPedestrianAi).
static MeleeObject cityAiToMelee(CityAiManager& owner, CityPlayback& playback, RetailAiObject object)
{
    if (!object) return object;
    if (object == owner.playerObject() || object == owner.playerVehicleObject())
        return playback.player ? meleeToken(playback.playerCombat) : nullptr;
    return object;
}
static RetailAiObject cityAiFromMelee(CityAiManager& owner, CityPlayback& playback, MeleeObject object)
{
    if (object && object == meleeToken(playback.playerCombat)) return owner.playerObject();
    return object;
}

// OG-423: the CityPlayback fight NPCs' AIManager controllers: Enable 0x33b490's AIManager::addAI(NPC*, 0) 0x340455
// (an NPC whose +428 is neither -1 nor 6; the fight records give +428 5, a GuardController in state 3) over the ported
// controllers (retail_ai.cpp). The controllers reach a fight NPC through CityFightAi::Npc (a RetailAiNpc resolved by name
// in the playback that raised the event, CityFightAi::scope); the operations no fight NPC reaches stay unported (throw).
// OG-463: the NPC side of the session's one AIManager (CityAiManager, CityPlayback::ai) instead of an AIManager and
// EventManager of its own. The fight bodies are MeleeNpc tokens; the manager's player is its one LevelObject
// (GetPlayer() + 4) and the player's car its Vehicle, so the NPC adapter translates: the player's token is the player
// object to the controllers, and the player object or his car is the player's token to MeleeNpc (whose player stands
// for his seat, as MeleeNpc::objectVehicle).
struct CityFightAi final : CityAiManager::Side {
    struct Scope {
        CityPlayback* playback = nullptr;
        const CityOpening* opening = nullptr;
        const CityTerrain* terrain = nullptr;
    };
    // The scope for the calls of one raise or addAI (nested raises restore the outer one).
    class ScopeGuard {
    public:
        ScopeGuard(CityFightAi& ai, CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain)
            : ai(ai), saved(ai.scope), player(playback), playerScope(*ai.owner, player)
        {
            ai.scope = Scope{&playback, &opening, &terrain};
            if (!saved) ai.removeDisabled(playback);
        }
        ~ScopeGuard() { ai.scope = saved; }
        ScopeGuard(const ScopeGuard&) = delete;
        ScopeGuard& operator=(const ScopeGuard&) = delete;

    private:
        CityFightAi& ai;
        std::optional<Scope> saved;
        CityPlaybackAiPlayer player;
        CityAiManager::PlayerScope playerScope;
    };

    // Run `f` with the MeleeNpc of a fight body (the player when `name` is "Player").
    template <class F> decltype(auto) with(std::string_view name, F&& f)
    {
        if (!scope) throw std::logic_error("CityPlayback AIManager: a controller call outside a raise or addAI.");
        auto& playback = *scope->playback;
        const auto& opening = *scope->opening;
        std::optional<MeleeBody> body;
        if (name == "Player") {
            if (!playback.player) throw std::logic_error("CityPlayback AIManager: no Player.");
            body = MeleeBody{&playback.playerCombat, &*playback.player, &playback.playerHealth, &openingPlayer(opening),
                             nullptr, "Player", true};
        } else if (const auto found = playback.locoOpponents.find(name); found != playback.locoOpponents.end()) {
            body = MeleeBody{&found->second.melee, &found->second.pose, &found->second.health,
                             meleeActorNamed(opening, name), &found->second, std::string(name), false};
        }
        if (!body || !body->actor)
            throw std::logic_error("CityPlayback AIManager: the controlled NPC " + std::string(name) + " is gone.");
        MeleeNpc npc(playback, opening, *scope->terrain, *body);
        return f(npc);
    }

    class Npc final : public RetailAiNpc {
    public:
        Npc(CityFightAi& ai, std::string name) : ai(ai), name(std::move(name)) {}
        CityFightOpponent* opponent()
        {
            if (!ai.scope) return nullptr;
            const auto found = ai.scope->playback->locoOpponents.find(name);
            return found == ai.scope->playback->locoOpponents.end() ? nullptr : &found->second;
        }
        CityFightOpponent& need()
        {
            if (auto* found = opponent()) return *found;
            throw std::logic_error("CityPlayback AIManager: the controlled NPC " + name + " is gone.");
        }
        RetailAiObject object() override
        {
            auto* found = opponent();
            return found ? meleeToken(found->melee) : nullptr;
        }
        std::uint32_t& flags356() override { return need().melee.flags356; }
        std::int32_t category428() override { return ai.with(name, [](MeleeNpc& n) { return n.record().fields[0]; }); }
        std::uint32_t flags4() override
        {
            auto& o = need();
            return o.melee.flags4 | (o.taggedForKill ? 4u : 0u);
        }
        std::uint32_t& movementFlags() override { return need().melee.movementFlags; }
        RetailAiObject target() override
        {
            return ai.fromMelee(ai.with(name, [](MeleeNpc& n) { return n.combatTarget(); }));
        }
        RetailAiPoint searchOrigin() override
        {
            auto& o = need();
            if (!o.melee.searchOrigin) throw std::logic_error("NPC +360 of " + name + " was never stored.");
            return *o.melee.searchOrigin;
        }
        // GuardController::onEvent 0x341f31 reads +372 for an EvNPC 1 in state 1 only after NPCController::onEvent
        // (bl at 0x341f38) has taken the 1 -> 3 transition, so the guard never reaches it (OG-439).
        std::array<float, 4> rotation372() override { meleeUnported("NPC +372 (GuardController EvNPC 1)"); }
        void goToNextPoint(bool) override { meleeUnported("NPC::goToNextPoint 0x2fe085"); }
        // OG-439: GuardController state 2 (0x3420cc: wait(5)).
        void wait(std::int32_t duration) override
        {
            ai.with(name, [&](MeleeNpc& n) { n.npcWait(duration); });
        }
        void goToLocation(const RetailAiPoint&) override { meleeUnported("NPC::goToLocation 0x2fd479"); }
        void runToLocation(const RetailAiPoint& point) override
        {
            ai.with(name, [&](MeleeNpc& n) { n.combatRunToLocation(point); });
        }
        void setTarget(RetailAiObject object) override
        {
            const auto token = ai.toMelee(object);
            ai.with(name, [&](MeleeNpc& n) { n.npcSetTarget(token); });
        }
        void attackTarget(RetailAiObject object) override
        {
            const auto token = ai.toMelee(object);
            ai.with(name, [&](MeleeNpc& n) { retailNpcAttackTarget(n, token); });
            auto& o = need();
            o.attacking = true;
            o.melee.attackIssued = true;
        }
        void goToVehicle(RetailAiObject vehicle, bool left, bool run, bool force, bool flag) override // OG-595
        {
            const auto token = ai.toMelee(vehicle);
            ai.with(name, [&](MeleeNpc& n) { n.npcGoToVehicle(token, left, run, force, flag); });
        }
        void clearOnAlert() override { ai.with(name, [](MeleeNpc& n) { retailNpcClearOnAlert(n); }); }
        void freeze() override { meleeUnported("NPC::freeze 0x2fe999"); }
        void flee(const RetailAiPoint&) override { meleeUnported("NPC::flee 0x2fea79"); }
        void goToIdle() override { ai.with(name, [](MeleeNpc& n) { n.combatGoToIdle(); }); }
        bool canSeeLevelObject(RetailAiObject object, RetailAiPoint& point) override
        {
            // LevelObject::canSeeLevelObject 0x317381 reads the object (GuardController's EvPlayer 9 / 10 pass getVehicle).
            // OG-595 deviation: an NPC who pulls the player out during a cinematic: PlayerTest::stopDriving clears +376 before
            // its EvPlayer 10, getVehicle 0x301231 then answers NULL in the cinematic, and the original reads address 0 here
            // (0x3174d0). The guard sees no car.
            if (!object && ai.scope && ai.scope->playback->inCinematic && ai.scope->playback->playerCarState372 &&
                ai.scope->playback->playerCarState372() == 14)
                return false;
            if (!object) throw std::logic_error("OG-463: LevelObject::canSeeLevelObject 0x317381 of a NULL object.");
            const auto token = ai.toMelee(object);
            return ai.with(name, [&](MeleeNpc& n) { return n.canSee(n.combatSelf(), token, point); });
        }
        void setRotation(const std::array<float, 4>&) override { meleeUnported("NPC vt+0x48 SetRotation"); }
        std::int32_t weaponType() override { return ai.with(name, [](MeleeNpc& n) { return n.weapon().weaponType(); }); }
        RetailAiPoint position() override { return ai.with(name, [](MeleeNpc& n) { return n.combatPosition(); }); }
        RetailAiPoint nextRandomPos(std::int32_t, std::int32_t, const RetailAiPoint&) override
        {
            meleeUnported("PhysicAttributes::GetNextRandomPos 0x31cf75");
        }
        bool isEnabled() override { return !need().disabled; }
        void enable() override { meleeUnported("NPC vt+0x74 enable"); }
        void disable() override { meleeUnported("NPC vt+0x78 disable"); }
        bool sceneVisible() override { meleeUnported("NPC scene node isVisible"); }
        void show() override { meleeUnported("Character::show 0x2f4659"); }
        void getOutOfVehicle(bool, bool) override { meleeUnported("Character::getOutOfVehicle 0x2f4ead"); }

        CityFightAi& ai;
        const std::string name;
    };

    // ---- CityAiManager::Side
    RetailAiNpc* npc(RetailAiObject object) override
    {
        for (auto& [name, adapter] : npcs)
            if (object && adapter->object() == object) return adapter.get();
        return nullptr;
    }
    std::optional<std::array<float, 3>> objectPosition(RetailAiObject object) override
    {
        if (!scope) return std::nullopt;
        return with("Player", [&](MeleeNpc& n) { return n.objectPosition(object); });
    }
    RetailRandom48* random48() override { return scope ? scope->playback->random48 : nullptr; }
    // NPC +428 of a fight body (its record's first field, as Npc::category428), for the WantedLevelManager's EvNPC.
    std::optional<std::int32_t> npcCategory(RetailAiObject object) override
    {
        if (!scope || !object) return std::nullopt;
        for (auto& [name, opponent] : scope->playback->locoOpponents) {
            if (meleeToken(opponent.melee) != object) continue;
            const auto* actor = meleeActorNamed(*scope->opening, name);
            if (actor && actor->npcRecord) return actor->npcRecord->fields[0];
        }
        return std::nullopt;
    }
    // The CityPlayback player's MeleeNpc position (the car's pose while he is seated, MeleeNpc::objectPosition).
    std::optional<std::array<float, 3>> playerPosition() override
    {
        if (!scope || !scope->playback->player) return std::nullopt;
        const auto token = meleeToken(scope->playback->playerCombat);
        return with("Player", [&](MeleeNpc& n) { return n.objectPosition(token); });
    }

    // The MeleeNpc token of an AIManager object: the player's object or his car is the player's token.
    MeleeObject toMelee(RetailAiObject object)
    {
        return scope ? cityAiToMelee(*owner, *scope->playback, object) : object;
    }
    RetailAiObject fromMelee(MeleeObject object)
    {
        return scope ? cityAiFromMelee(*owner, *scope->playback, object) : object;
    }

    // OG-463: NPC::disable 0x2fec29 calls AIManager::removeAI(NPC*) (0x2fec50) for an enabled NPC: a disabled fight NPC
    // has no controller, so no later raise reaches it (with one AIManager an EvPlayer reaches every NPC controller).
    // CityRender disables a fight body by its CityFightOpponent::disabled word at many sites; the controller goes at the
    // next outermost AIManager call of the playback (no AI event reaches it in between).
    void removeDisabled(CityPlayback& playback)
    {
        for (auto it = npcs.begin(); it != npcs.end();) {
            const auto found = playback.locoOpponents.find(it->first);
            if (found != playback.locoOpponents.end() && found->second.disabled) {
                owner->manager().removeAI(*it->second);
                it = npcs.erase(it);
            } else {
                ++it;
            }
        }
    }

    explicit CityFightAi(std::shared_ptr<CityAiManager> manager) : owner(std::move(manager)) { owner->setNpcSide(this); }
    // NPC::clean 0x2fd869's AIManager::removeAI 0x3407e5 of every fight NPC (the controllers detach and go), then the
    // side leaves the manager.
    ~CityFightAi() override
    {
        for (auto& [name, adapter] : npcs) owner->manager().removeAI(*adapter);
        npcs.clear();
        owner->setNpcSide(nullptr);
    }
    CityFightAi(const CityFightAi&) = delete;
    CityFightAi& operator=(const CityFightAi&) = delete;

    void add(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain, const std::string& name)
    {
        ScopeGuard guard(*this, playback, opening, terrain);
        auto& adapter = *npcs.insert_or_assign(name, std::make_unique<Npc>(*this, name)).first->second;
        owner->manager().addAI(adapter, 0);
    }
    // AIManager::removeAI 0x3407e5 of a respawned NPC's earlier controller.
    void remove(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain, const std::string& name)
    {
        const auto found = npcs.find(name);
        if (found == npcs.end()) return;
        ScopeGuard guard(*this, playback, opening, terrain);
        owner->manager().removeAI(*found->second);
        npcs.erase(found);
    }
    std::optional<uint32_t> state(std::string_view name) const
    {
        const auto found = npcs.find(name);
        if (found == npcs.end()) return std::nullopt;
        for (const auto& controller : owner->manager().npcControllers())
            if (&controller->controlled() == found->second.get()) return controller->stateValue();
        return std::nullopt;
    }

    std::shared_ptr<CityAiManager> owner;
    std::optional<Scope> scope;
    std::map<std::string, std::unique_ptr<Npc>, std::less<>> npcs;
};

// OG-501: the SpawnPoint pedestrians' AIManager controllers: SpawnPoint::spawn 0x3067d5's AIManager::getInstance()->
// addAI(npc, 0) (0x306966, after OnSpawn and PhysicAttributes::Init) for an s_type-5 object, over the ported controllers
// (retail_ai.cpp): NPC +428 0 a CivPassiveController on civ_passive and 6 one on npc_scripted (AIManager::addAI
// 0x340455). The pedestrian side of the session's one AIManager (CityPlayback::ai). Each controller's NPC is a Npc
// adapter of one SpawnPoint slot; it reaches the pedestrian through its body entry (CityCharacterBodies::pedestrians, whose
// owner is the playback, opening and terrain of the current call), so no scope of its own is needed. NPC::OnDespawn's
// EvNPCDespawn / NPC::clean's AIManager::removeAI 0x3407e5 (CityPlayback::releasePedestrianBody) removes it, as does
// NPC::die's EvNPCDeath (AIManager::onEvent 0x340741). The calls the CivPassiveController makes on CityRender's path
// (goToNextPoint, flee and its GetNextRandomPos / GetPosition, freeze, wait) are ported; the others (state 8's SetTarget
// and target, which no transition of a SpawnPoint pedestrian reaches) stay unported (throw).
// OG-537: Character::getOutOfVehicle 0x2f4ead of a crew pedestrian (defined after CityPedestrianAi).
void cityPedestrianGetOutOfVehicle(CityCharacterBodies::Entry& e, bool left, bool markExit);
struct CityPedestrianAi final : CityAiManager::Side {
    class Npc final : public RetailAiNpc {
    public:
        Npc(CityPedestrianAi& ai, size_t slot, RetailAiObject token, std::int32_t category)
            : ai(ai), slot(slot), token(token), category(category)
        {
        }
        // The body entry of the slot (the pedestrian's NPC words, pose and MeleeNpc); none: the pedestrian has no body
        // (no vehicle world or no player at its spawn), which no car, shot or explosion reaches.
        CityCharacterBodies::Entry& entry(const char* what)
        {
            const auto bodies = ai.bodies.lock();
            if (bodies)
                if (const auto found = bodies->pedestrians.find(slot); found != bodies->pedestrians.end())
                    return *found->second;
            throw std::logic_error(std::string("OG-501: ") + what + " of the controller of SpawnPoint pedestrian " +
                                   std::to_string(slot) + ", which has no body entry.");
        }
        CityPedestrianNpc& words(const char* what) { return cityPedestrianNeed(entry(what), what); }
        template <class F> decltype(auto) with(const char* what, F&& f)
        {
            auto& e = entry(what);
            auto npc = cityPedestrianMelee(e, cityPedestrianBody(e, what));
            return f(npc);
        }

        RetailAiObject object() override { return token; }
        std::uint32_t& flags356() override { return words("NPC +356").melee.flags356; }
        std::int32_t category428() override { return category; }
        std::uint32_t flags4() override { return words("LevelObject +4").melee.flags4; }
        std::uint32_t& movementFlags() override { return words("Character +236").melee.movementFlags; }
        // Character +260 (OG-524: a CopController's or CivAgressiveController's target; the player's melee token is the
        // AIManager's player object, as CityFightAi::fromMelee maps it).
        RetailAiObject target() override
        {
            return with("Character +260", [&](MeleeNpc& n) { return ai.fromMelee(n.playback, n.combatTarget()); });
        }
        RetailAiPoint searchOrigin() override { meleeUnported("NPC +360 of a SpawnPoint pedestrian"); }
        std::array<float, 4> rotation372() override { meleeUnported("NPC +372 of a SpawnPoint pedestrian"); }
        // A pedestrian without a body entry still has NPC::init's words (CityPlayback::updatePedestrian refuses any other),
        // which cityPedestrianGoToNextPoint leaves as they are.
        void goToNextPoint(bool) override
        {
            const auto bodies = ai.bodies.lock();
            if (!bodies || !bodies->pedestrians.count(slot)) return;
            cityPedestrianGoToNextPoint(words("NPC::goToNextPoint"));
        }
        void wait(std::int32_t duration) override
        {
            with("NPC::wait", [&](MeleeNpc& n) { n.npcWait(duration); });
        }
        // CopController::switchState(6) is its only AI caller, and no cop row leads to state 6.
        void goToLocation(const RetailAiPoint&) override { meleeUnported("NPC::goToLocation 0x2fd479 (pedestrian)"); }
        // OG-524: CopController::switchState(10) 0x341139 (to the lost target's place): NPC::runToLocation 0x2fd789, as a
        // fight NPC's (MeleeNpc::combatRunToLocation: +356 2, Character::setDestination(100), Character::runToLocation).
        void runToLocation(const RetailAiPoint& point) override
        {
            with("NPC::runToLocation", [&](MeleeNpc& n) { n.combatRunToLocation(point); });
        }
        // OG-524: NPC::SetTarget 0x3009d1 (vt+0xdc) of a CopController / CivAgressiveController (MeleeNpc::npcSetTarget:
        // cityNpcSetTarget, the cop's alert line included).
        void setTarget(RetailAiObject object) override
        {
            with("NPC::SetTarget", [&](MeleeNpc& n) { n.npcSetTarget(ai.toMelee(n.playback, object)); });
        }
        // OG-524: NPC::attackTarget(LevelObject*) 0x2fe339 (retailNpcAttackTarget): equipWeapon(false, false), the target,
        // +356 |= 0x40 (NPC::Update's attack branch then runs NPC::attackTarget() 0x2ff5d1, CityPlayback::updatePedestrian).
        void attackTarget(RetailAiObject object) override
        {
            with("NPC::attackTarget", [&](MeleeNpc& n) { retailNpcAttackTarget(n, ai.toMelee(n.playback, object)); });
            ++entry("NPC::attackTarget").owner->playback->pedestrianAttackTargets;
        }
        // OG-524: CopController::switchState(8) / onEvent(EvPlayer 9) 0x341139 / 0x341381: the arrest attempt on the
        // seated player's car (NPC::goToVehicle 0x2fe169 with run, force and flag: the run to the car door, then
        // NPC::Update's Character::enterVehicle 0x2f50c8 at the arrival, which pulls the player out): OG-595, MeleeNpc::
        // npcGoToVehicle. A call that held the NPC where it is is counted, never silent (CityPlayback::
        // pedestrianUnboundCalls, printed by the smoke).
        void goToVehicle(RetailAiObject vehicle, bool left, bool run, bool force, bool flag) override
        {
            const auto held = [&] {
                std::uint64_t sum = 0;
                for (const auto& [reason, count] : entry("NPC::goToVehicle").owner->playback->vehicleApproachHolds) sum += count;
                return sum;
            };
            const auto before = held();
            with("NPC::goToVehicle",
                 [&](MeleeNpc& n) { n.npcGoToVehicle(ai.toMelee(n.playback, vehicle), left, run, force, flag); });
            if (held() != before)
                ++entry("NPC::goToVehicle").owner->playback->pedestrianUnboundCalls
                  ["NPC::goToVehicle 0x2fe169 (CopController arrest of the seated player)"];
        }
        // OG-524: NPC::clearOnAlert 0x2febc9 (retailNpcClearOnAlert: SetTarget(NULL), EvNPC 19 when +356 has 0x200, then
        // +356 &= ~0x12380): CopController's EvPlayer 10 / 11 and EvWantedEscaped / EvWantedLevelChanged at level 0.
        void clearOnAlert() override
        {
            with("NPC::clearOnAlert", [](MeleeNpc& n) { retailNpcClearOnAlert(n); });
        }
        // CivPassiveController::switchState(4) (EvNPC 3: NPC::notifyTargeted 0x2fedad with a gun, which
        // no CityRender pedestrian gets: the player's lock takes only fight NPCs; EvNPC 2 has no sender in the library).
        void freeze() override
        {
            with("NPC::freeze", [](MeleeNpc& n) { retailNpcFreeze(n.context()); });
        }
        // CivPassiveController::switchState(5) 0x340bb4: NPC::flee 0x2fea79 (retailNpcFlee).
        void flee(const RetailAiPoint& point) override
        {
            auto& e = entry("NPC::flee");
            auto& npc = cityPedestrianNeed(e, "NPC::flee");
            const bool alive = npc.health > 0; // NPC::flee's isDead (vt+0x54) as MeleeNpc::combatIsDead reads it
            auto n = cityPedestrianMelee(e, cityPedestrianBody(e, "NPC::flee"));
            retailNpcFlee(n.context(), point);
            if (!alive) return;
            // Character::setDestination's store (MeleeNpc::npcSetDestination), as Entry::setDestination keeps it.
            npc.destination = npc.melee.destination;
            npc.destinationLimitSquared = npc.melee.destinationLimitSquared;
            ++e.owner->playback->pedestrianFlees;
        }
        void goToIdle() override { with("Character::goToIdle", [](MeleeNpc& n) { n.combatGoToIdle(); }); }
        // OG-524: LevelObject::canSeeLevelObject 0x317381 (MeleeNpc::canSee).
        bool canSeeLevelObject(RetailAiObject object, RetailAiPoint& point) override
        {
            if (!object) throw std::logic_error("OG-524: LevelObject::canSeeLevelObject 0x317381 of a NULL object.");
            return with("LevelObject::canSeeLevelObject",
                        [&](MeleeNpc& n) { return n.canSee(n.combatSelf(), ai.toMelee(n.playback, object), point); });
        }
        void setRotation(const std::array<float, 4>&) override { meleeUnported("NPC vt+0x48 SetRotation (pedestrian)"); }
        std::int32_t weaponType() override { return with("NPC weapon", [](MeleeNpc& n) { return n.weapon().weaponType(); }); }
        // vt+0x30 NPC::GetPosition: the scene node, +156 above the pose (OG-668).
        RetailAiPoint position() override
        {
            return with("NPC::GetPosition", [](MeleeNpc& n) { return n.combatPosition(); });
        }
        // getPhysicAttributes() (+24) -> GetNextRandomPos(slot, mode, position) 0x31cf75 on the pedestrian's PhysicInfo:
        // its selected triangle (the pose's ground triangle, PhysicAttributes' live height triangle) and its random-edge
        // cursor (CityPedestrianNpc::randomEdge), with the application lrand48 stream.
        RetailAiPoint nextRandomPos(std::int32_t physicSlot, std::int32_t mode, const RetailAiPoint& from) override
        {
            auto& e = entry("PhysicAttributes::GetNextRandomPos");
            auto& npc = cityPedestrianNeed(e, "PhysicAttributes::GetNextRandomPos");
            if (physicSlot != 0)
                throw std::logic_error("OG-501: GetNextRandomPos of a pedestrian's PhysicInfo other than [0].");
            const auto& terrain = *e.owner->terrain;
            auto& playback = *e.owner->playback;
            auto* pose = e.pose();
            if (!terrain.heightmap || !pose)
                throw std::logic_error("OG-501: GetNextRandomPos of a pedestrian without the heightmap or its pose.");
            if (!playback.random48)
                throw std::logic_error("OG-501: GetNextRandomPos without the application RetailRandom48 stream.");
            struct Source final : RetailRandomPositionSource {
                RetailRandom48& random;
                explicit Source(RetailRandom48& r) : random(r) {}
                std::int32_t lrand48() override { return static_cast<std::int32_t>(random.lrand48()); }
            } source{*playback.random48};
            RetailHeightState state;
            if (pose->groundTriangle) state.triangle = terrain.groundNavigation.at(*pose->groundTriangle);
            auto& cursor = npc.randomEdge;
            state.randomEdge.edge = cursor.edge;
            state.randomEdge.triangle = {cursor.buffer, cursor.indexOffset};
            state.randomEdge.laneOrdinal = cursor.laneOrdinal;
            state.randomEdge.intersectionSeen = cursor.intersectionSeen;
            RetailRandomPosition random(terrain.heightmap->heightTerrain(), source);
            const auto point = random.next(state, mode, from);
            ++playback.pedestrianRandomPositions;
            cursor.edge = state.randomEdge.edge;
            cursor.buffer = state.randomEdge.triangle.buffer;
            cursor.indexOffset = state.randomEdge.triangle.indexOffset;
            cursor.laneOrdinal = state.randomEdge.laneOrdinal;
            cursor.intersectionSeen = state.randomEdge.intersectionSeen;
            return point;
        }
        bool isEnabled() override { meleeUnported("LevelObject::isEnabled (pedestrian controller)"); }
        void enable() override { meleeUnported("NPC vt+0x74 enable (pedestrian)"); }
        void disable() override { meleeUnported("NPC vt+0x78 disable (pedestrian)"); }
        bool sceneVisible() override { meleeUnported("NPC scene node isVisible (pedestrian)"); }
        void show() override { meleeUnported("Character::show 0x2f4659 (pedestrian)"); }
        // OG-537: Character::getOutOfVehicle 0x2f4ead of a crew pedestrian (CopVehicleController's EvNPCVehicle 23 case).
        void getOutOfVehicle(bool left, bool markExit) override
        {
            cityPedestrianGetOutOfVehicle(entry("Character::getOutOfVehicle"), left, markExit);
        }

        CityPedestrianAi& ai;
        const size_t slot;
        const RetailAiObject token;
        const std::int32_t category;
    };

    // OG-524: the MeleeNpc token of an AIManager object and back (cityAiToMelee / cityAiFromMelee, as CityFightAi's).
    MeleeObject toMelee(CityPlayback& playback, RetailAiObject object) { return cityAiToMelee(*owner, playback, object); }
    RetailAiObject fromMelee(CityPlayback& playback, MeleeObject object)
    {
        return cityAiFromMelee(*owner, playback, object);
    }

    // ---- CityAiManager::Side
    RetailAiNpc* npc(RetailAiObject object) override
    {
        for (auto& [slot, adapter] : npcs)
            if (object && adapter->object() == object) return adapter.get();
        for (auto& [slot, adapter] : crew) // OG-537: a seated or exiting crew NPC (no controller yet)
            if (object && adapter->object() == object) return adapter.get();
        return nullptr;
    }
    std::optional<std::array<float, 3>> objectPosition(RetailAiObject object) override
    {
        for (auto& [slot, adapter] : npcs)
            if (object && adapter->object() == object) return adapter->position();
        return std::nullopt;
    }
    std::optional<std::int32_t> npcCategory(RetailAiObject object) override
    {
        for (auto& [slot, adapter] : npcs)
            if (object && adapter->object() == object) return adapter->category;
        return std::nullopt;
    }

    explicit CityPedestrianAi(std::shared_ptr<CityAiManager> manager) : owner(std::move(manager))
    {
        owner->setPedestrianSide(this);
    }
    // NPC::clean's AIManager::removeAI of every pedestrian that still has a controller, then the side leaves the manager.
    ~CityPedestrianAi() override
    {
        for (auto& [slot, adapter] : npcs) owner->manager().removeAI(*adapter);
        npcs.clear();
        crew.clear();
        owner->setPedestrianSide(nullptr);
    }
    CityPedestrianAi(const CityPedestrianAi&) = delete;
    CityPedestrianAi& operator=(const CityPedestrianAi&) = delete;

    void remove(size_t slot)
    {
        crew.erase(slot); // OG-537: a crew NPC despawned before its exitVehicle (no controller to remove)
        const auto found = npcs.find(slot);
        if (found == npcs.end()) return;
        owner->manager().removeAI(*found->second);
        npcs.erase(found);
    }
    std::optional<uint32_t> state(size_t slot) const
    {
        const auto found = npcs.find(slot);
        if (found == npcs.end()) return std::nullopt;
        for (const auto& controller : owner->manager().npcControllers())
            if (&controller->controlled() == found->second.get()) return controller->stateValue();
        return std::nullopt;
    }
    bool controls(const RetailNpcController& controller) const
    {
        for (const auto& [slot, adapter] : npcs)
            if (&controller.controlled() == adapter.get()) return true;
        return false;
    }

    std::shared_ptr<CityAiManager> owner;
    std::weak_ptr<CityCharacterBodies> bodies;
    std::map<size_t, std::unique_ptr<Npc>> npcs;
    // OG-537: the AIManager NPC of each crew pedestrian from GameObjectManager::spawnNPCInVehicle 0x316331 until
    // Character::exitVehicle 0x2f6001's addAI(npc, 8) moves it to `npcs` (the controller's NPC is the same object).
    std::map<size_t, std::unique_ptr<Npc>> crew;
};

void CityPlayback::addPedestrianAi(const CityOpening& opening, const CityTerrain& terrain, size_t slot, uint32_t initial)
{
    if (!pedestrian) throw std::logic_error("OG-501: a SpawnPoint pedestrian's addAI without the renderer's slots.");
    const auto resolved = pedestrian(slot);
    if (!resolved.pose || !resolved.npc) throw std::logic_error("OG-501: AIManager::addAI of an empty SpawnPoint slot.");
    const auto category = cityPedestrianRecord(*resolved.npc).fields[0];
    // AIManager::addAI 0x340455's switch on NPC +428: 0 and 6 a CivPassiveController (OG-501); OG-524: 1 / 2 a
    // CivAgressiveController, 3 a CopController (state 1, then onEvent(EvWantedLevelChanged) before the append). No
    // SpawnPoint metatype has +428 5 (GuardController) or another value (metatypes.gmap: 0 PedMan..., 1 GangGirlA/B and
    // MammaA/B, 2 the gang men, 3 FatCop, 6 the prisoners and the Warden); one would be refused here.
    if (category != 0 && category != 1 && category != 2 && category != 3 && category != 6)
        throw std::logic_error("OG-524: AIManager::addAI of a SpawnPoint pedestrian with NPC +428 " + std::to_string(category) +
                               " (no SpawnPoint metatype has it; its controller is not bound for pedestrians).");
    if (category != 0 && category != 6 && cityOg524NoCopAi()) return; // the review diagnostic (city_view.h)
    if (!pedestrianAi) pedestrianAi = std::make_shared<CityPedestrianAi>(aiManager());
    if (pedestrianAi->owner != ai)
        throw std::logic_error("OG-501: the pedestrians' AIManager side belongs to another AIManager.");
    // OG-524: an attacking controller (CivAgressive, Cop) drives its NPC's combat words through its body entry (the
    // pedestrian's MeleeNpc). A pedestrian spawned without a body (no vehicle world or no player at its spawn: no car, shot
    // or explosion reaches it either) cannot run them: it keeps no controller, counted (never silent).
    if (category != 0 && category != 6 &&
        (!characterBodies || !characterBodies->pedestrians.count(slot))) {
        ++pedestrianUnboundCalls["AIManager::addAI 0x340455 (an attacking controller of a SpawnPoint pedestrian without "
                                 "its body)"];
        return;
    }
    // OG-537: a crew NPC keeps its AIManager NPC (the one spawnNPCInVehicle returned) under its controller.
    std::unique_ptr<CityPedestrianAi::Npc> crewNpc;
    if (const auto found = pedestrianAi->crew.find(slot); found != pedestrianAi->crew.end()) {
        crewNpc = std::move(found->second);
        pedestrianAi->crew.erase(found);
    }
    pedestrianAi->remove(slot); // a respawned slot's earlier controller (its despawn removed it already)
    AiScope scope(*this, opening, terrain);
    auto& adapter = *pedestrianAi->npcs
                         .insert_or_assign(slot, crewNpc ? std::move(crewNpc)
                                                         : std::make_unique<CityPedestrianAi::Npc>(
                                                               *pedestrianAi, slot, meleeToken(resolved.npc->melee), category))
                         .first->second;
    scope.manager().manager().addAI(adapter, initial);
}

void cityPedestrianAiRemove(CityPlayback& playback, size_t slot)
{
    if (playback.pedestrianAi) playback.pedestrianAi->remove(slot);
}

bool cityPedestrianControlled(const CityPlayback& playback, size_t slot)
{
    return playback.pedestrianAi && playback.pedestrianAi->npcs.count(slot) != 0;
}

bool CityPlayback::pedestrianHasAi(size_t slot) const { return cityPedestrianControlled(*this, slot); }

// ---------------------------------------------------------------- OG-537: the police car crew (WANTED.md "OG-537")
namespace {
// Character::positionInVehicle 0x2f4a79's seat point (a non-player: collisionBody->SetXForm(x / 100, y / 100), no SetPosition):
// the door dummy's absolute position plus GetRight * 118 (111 low; minus GetRight for the right door) and GetFront * 21
// (11 low), retailCharacterSeatPosition's arithmetic. The pose (NPC::UpdateSceneNode's node) follows the body: its x / y,
// and the height of the ground there.
void cityCrewPlace(CityCharacterBodies::Entry& e, CityPlayerPose& pose, const std::array<float, 3>& point)
{
    if (!e.body || !e.body->alive()) throw std::logic_error("OG-537: a crew pedestrian placed without its body.");
    std::array<float, 3> next{point[0], point[1], pose.groundZ()};
    // OG-662: a car that stands high above the ground. NPC::Update 0x2fff8c gives the NPC PhysicAttributes::GetHeight
    // 0x31ff49 of the triangle the car selected, which has no limit to the drop: he is on the ground at once.
    auto hit = e.owner->terrain->groundContact(next, pose.groundTriangle);
    if (!hit) hit = e.owner->terrain->groundContact(next, pose.groundTriangle, 42, 1e6f);
    if (hit) {
        next[2] = hit->height;
        pose.groundTriangle = hit->triangle;
    }
    e.body->place(next);
    pose.position = next;
    e.synced = std::array<float, 2>{next[0], next[1]};
}
void cityCrewSeat(CityCharacterBodies::Entry& e, CityPlayerPose& pose, const CityVehiclePhysics::SeatFrame& frame, bool left)
{
    const std::array<float, 3> door{frame.door[12], frame.door[13], frame.door[14]};
    cityCrewPlace(e, pose, retailCharacterSeatPosition(left, frame.low, door, frame.right, frame.front));
}
// OG-621: a crew whose +188 names a car that left the world is a state the original cannot reach: GameObjectManager::
// despawn's Vehicle::OnDespawn 0x310e75 (vt+0xa0 at 0x310ec2) and Vehicle::disable 0x310fa9 (0x311036) both run
// Vehicle::cleanTargets 0x30a491, whose getVehicle == this row stores +188 = NULL (0x30a4e8) before the car goes, and
// ~Vehicle 0x311499 walks no object list (it runs only at the pool's teardown). On CityRender only a car removal
// without cleanTargets (OPENGANGSTAR_OG617_LEGACY_TARGETS=1) leaves it.
std::shared_ptr<CityVehiclePhysics> cityCrewVehicle(CityPedestrianNpc& npc, const char* callee)
{
    auto car = npc.vehicle.lock();
    if (!car)
        throw std::logic_error(std::string("OG-621: ") + callee + " of a crew pedestrian whose car left the world while "
                               "it was Character +188 (the car's Vehicle::cleanTargets setVehicle(NULL) did not run).");
    return car;
}
// OG-621: Character::setVehicle 0x2f14ad (the vt+0xb8 slot of _ZTV9Character and _ZTV3NPC) with NULL on a crew
// pedestrian: `str r1, [r0, #0xbc]` and nothing else. +236 (0x400 seated, 0x10000 getting out), the hidden word, +256,
// the collision body and the car's words (+696 driver, immobilized) stay as they are.
void cityCrewSetVehicleNull(CityPedestrianNpc& npc)
{
    npc.vehicle.reset();
    npc.inVehicle = false;
}

// OG-617: Character +196 (+0xc4) of a CityRender Character as Vehicle::cleanTargets 0x30a491 (0x30a4d2..0x30a50c) and
// Vehicle::OnDespawn's PlayerTest +0xc8 (0x310ecc..0x310f54) load and clear it: its CityCharacterBody's word (the only
// store is ContactListener::Add's characterVehicle, on the body; a Character without a body holds NULL). A word that
// names a car which left the world (~CityVehiclePhysics' gone car, CityCharacterBody::lastHitVehicle NULL while
// hitByVehicle) names the original's disabled pooled Vehicle: `goneVehicle` stands for that object, which is no live
// car's Box2DUserInfo owner identity, so the compare with a live car is false as in the original.
class CityLastHitVehicle final : public RetailCharacterLastHitVehicle {
  public:
    explicit CityLastHitVehicle(CityCharacterBody* body, std::uint64_t* cleared = nullptr) : body_(body), cleared_(cleared)
    {
    }
    RetailPhysicsOwnerState* lastHitVehicleIdentity() override
    {
        if (!body_ || !body_->hitByVehicle()) return nullptr;
        if (auto* car = body_->lastHitVehicle()) return &car->ownerIdentity();
        static RetailPhysicsOwnerState goneVehicle{3, 0, 0, 0};
        return &goneVehicle;
    }
    void clearLastHitVehicle() override
    {
        if (!body_) throw std::logic_error("OG-617: Character +196 cleared on a Character without its body.");
        body_->clearHitByVehicle();
        if (cleared_) ++*cleared_;
    }

  private:
    CityCharacterBody* body_;
    std::uint64_t* cleared_; // the probe's count (NULL: none)
};

// OG-617: one CityRender NPC (category 5, s_type 5) as Vehicle::cleanTargets 0x30a491's shared body reads and clears it.
struct CityCleanTargetsNpc final : RetailVehicleCleanTargetsCharacter {
    CityPlayback& playback;
    CityMeleeState& melee;
    std::int32_t metatype;             // LevelObject::GetMetatype (NPC::SetTarget's NPC::isCop)
    CityLastHitVehicle lastHit;        // Character +196
    CityPedestrianNpc* crew = nullptr; // a SpawnPoint pedestrian's Character +188 in its car (NULL: a fight NPC)
    CityCleanTargetsNpc(CityPlayback& p, CityMeleeState& m, std::int32_t type, CityCharacterBody* body,
                        CityPedestrianNpc* pedestrian)
        : playback(p), melee(m), metatype(type), lastHit(body, &p.cleanedLastHitVehicles), crew(pedestrian)
    {
    }
    bool targets(const RetailVehicle& car) override { return melee.vehicleTarget == &car; } // +0x104
    void setTargetNull() override // vt+0xdc NPC::SetTarget(NULL) 0x3009d1 (MeleeNpc::npcSetTargetTo(nullptr, 0, none))
    {
        cityNpcSetTarget(playback, melee, metatype, nullptr, std::nullopt);
        melee.vehicleTargetMaxHealth = 0;
        ++playback.cleanedVehicleTargets;
    }
    RetailCharacterLastHitVehicle& lastHitVehicle() override { return lastHit; } // +0xc4
    RetailVehicle* vehicle() override // vt+0xbc Character::getVehicle 0x2f1459: Character +188
    {
        if (!crew || !crew->inVehicle) { // OG-595: the car the NPC is on its way to
            const auto car = melee.approachVehicle.lock();
            return car ? &car->vehicle() : nullptr;
        }
        return &cityCrewVehicle(*crew, "Vehicle::cleanTargets 0x30a4da's Character::getVehicle")->vehicle();
    }
    void setVehicleNull() override // vt+0xb8 Character::setVehicle(NULL) 0x2f14ad (OG-621)
    {
        melee.approachVehicle.reset(); // OG-595
        if (crew) cityCrewSetVehicleNull(*crew);
    }
};
} // namespace

void CityPlayback::cleanVehicleTargets(const CityOpening& opening, const CityTerrain& terrain, RetailVehicle& car,
                                       std::vector<CityListZeroObject> objects)
{
    fightNpcObjects(opening, objects);
    // GameObjectList::Add 0x314b0c appends: list 0 runs in Add order (equal sequences keep the caller's order).
    std::stable_sort(objects.begin(), objects.end(),
                     [](const CityListZeroObject& a, const CityListZeroObject& b) { return a.added < b.added; });
    auto* bodies = characterBodies.get();
    const auto bodyOf = [&](const std::string& key) -> CityCharacterBody* {
        auto* e = bodies ? bodies->find(key) : nullptr;
        return e && e->body && e->body->alive() ? e->body.get() : nullptr;
    };
    for (const auto& object : objects) {
        switch (object.kind) {
        case CityListZeroObject::Kind::spawnSlot: {
            if (!pedestrian) throw std::logic_error("OG-617: Vehicle::cleanTargets over SpawnPoint slots without the renderer's slots.");
            const auto slot = pedestrian(object.index);
            if (!slot.npc) break; // a car (category 3, below) or a pose without NPC words (no +260 / +196 / +188)
            CityCharacterBody* body = nullptr;
            if (bodies)
                if (const auto found = bodies->pedestrians.find(object.index);
                    found != bodies->pedestrians.end() && found->second->body && found->second->body->alive())
                    body = found->second->body.get();
            CityCleanTargetsNpc npc(*this, slot.npc->melee, slot.npc->metatype, body, slot.npc);
            retailVehicleCleanCharacterTargets(car, npc);
            break;
        }
        case CityListZeroObject::Kind::payphoneAttacker: {
            const auto* actor = meleeActorNamed(opening, payphoneAttack->attacker);
            if (!actor) throw std::logic_error("OG-617: the payphone attacker " + payphoneAttack->attacker + " has no actor.");
            CityCleanTargetsNpc npc(*this, payphoneMelee, actor->npcMetatype, bodyOf("payphone:" + payphoneAttack->attacker),
                                    nullptr);
            retailVehicleCleanCharacterTargets(car, npc);
            break;
        }
        case CityListZeroObject::Kind::fightOpponent: {
            const auto& actor = opening.actors.at(object.index);
            CityCleanTargetsNpc npc(*this, locoOpponents.at(actor.name).melee, actor.npcMetatype, bodyOf(actor.name), nullptr);
            retailVehicleCleanCharacterTargets(car, npc);
            break;
        }
        case CityListZeroObject::Kind::releasedCar:
            throw std::logic_error("OG-617: Vehicle::cleanTargets got the released car as a list-0 Character.");
        }
    }
    // Category 3: Vehicle::cleanTargets' +0x8c (aiTarget) of every other Vehicle (0x30a4fe..0x30a508).
    if (terrain.heightmap)
        for (auto* other : terrain.heightmap->vehicleWorld().vehicleList()) retailVehicleCleanVehicleTarget(car, *other);
}

void CityPlayback::cleanPlayerVehicleRows(RetailVehicle& car)
{
    // 0x310ecc..0x310ed4 / 0x310f54: PlayerTest +0xc8 (the player Character's +196) == this: = NULL.
    CityCharacterBody* body = nullptr;
    if (characterBodies && characterBodies->player && characterBodies->player->body &&
        characterBodies->player->body->alive())
        body = characterBodies->player->body.get();
    CityLastHitVehicle lastHit(body);
    if (lastHit.lastHitVehicleIdentity() == &car.ownerIdentity()) lastHit.clearLastHitVehicle();
    // 0x310ed6..0x310ede: +0x108 (the player Character's +260) == this. OG-617 review: reachable in the original (a tap
    // on a car: CameraManager::tappedTarget's second getClickedTarget pass, 0x33307a, takes s_type 3 objects, then
    // _SetTarget(hit, true)); not on CityRender, whose tappedTarget offers only the lock Characters and whose +0x108 is
    // locoLockTarget / payphoneTargetLocked (Character names). This throw marks the row for when car taps are ported.
    if (playerCombat.vehicleTarget == &car)
        throw std::logic_error("OG-617: Vehicle::OnDespawn 0x310f68's Character::SetTarget(NULL) / PlayerTest::_SetTarget(NULL, "
                               "true) 0x301261 of the player's +260 naming the despawned car (no CityRender receiver).");
}

RetailAiNpc& CityPlayback::pedestrianInitInVehicle(const CityOpening& opening, const CityTerrain& terrain, size_t slot,
                                                   const std::shared_ptr<CityVehiclePhysics>& car)
{
    if (!car) throw std::logic_error("OG-537: Character::initInVehicle 0x2f48b1 without the police car.");
    if (!pedestrian) throw std::logic_error("OG-537: a crew pedestrian without the renderer's slots.");
    const auto resolved = pedestrian(slot);
    if (!resolved.pose || !resolved.npc) throw std::logic_error("OG-537: Character::initInVehicle of an empty slot.");
    if (!characterBodies || !characterBodies->pedestrians.count(slot))
        throw std::logic_error("OG-537: Character::initInVehicle 0x2f48b1 reads the crew's collision body (Character::"
                               "initPhysic at its OnSpawn), which is missing (original NULL dereference).");
    auto& e = *characterBodies->pedestrians.at(slot);
    auto& npc = *resolved.npc;
    auto& pose = *resolved.pose;
    auto& v = car->vehicle();
    npc.hidden = true;     // Character::hide 0x2f31bd
    npc.vehicle = car;     // setVehicle (vt+0xb8)
    npc.inVehicle = true;
    // Vehicle::setDriver 0x308e49 (+696 = this; a non-Player: +968 = GetMetatype, +972 = Character +240, the record's
    // driver behaviour). The contact record's driver is the crew's body owner.
    v.setDriver(meleeToken(npc.melee), const_cast<RetailPhysicsOwnerState*>(&e.body->owner()));
    v.setDriverRecord(npc.metatype, cityPedestrianRecord(npc).fields[5]);
    npc.melee.movementFlags |= 0x400u;
    e.body->removeCollisions();
    // SetPosition(vehicle->GetPosition()), then the scene node's rotation quaternion(0, 0, pi / 2) * quaternion(the car's
    // absolute transformation) (retailCharacterSeatRotation), then the body at the left door's seat point.
    const auto frame = car->seatFrame(true);
    pose.position = frame.position;
    pose.yaw = meleeYaw(retailCharacterSeatRotation(frame.absolute));
    cityCrewSeat(e, pose, frame, true);
    // setAnimation(Vehicle::getSeatedAnimation 0x308f1d, 1.0f, false, false, false).
    auto n = cityPedestrianMelee(e, cityPedestrianBody(e, "Character::initInVehicle"));
    n.combatSetAnimation(frame.low ? 25 : 24, 1.f, false, false, false);
    ++crewSeated;
    if (!pedestrianAi) pedestrianAi = std::make_shared<CityPedestrianAi>(aiManager());
    if (pedestrianAi->owner != ai) throw std::logic_error("OG-537: the pedestrians' AIManager side belongs to another AIManager.");
    pedestrianAi->bodies = characterBodies; // (as an AiScope binds them: the crew NPC reaches its body entry)
    pedestrianAi->remove(slot);
    auto& adapter = pedestrianAi->crew[slot];
    adapter = std::make_unique<CityPedestrianAi::Npc>(*pedestrianAi, slot, meleeToken(npc.melee),
                                                      cityPedestrianRecord(npc).fields[0]);
    return *adapter;
}

namespace { // (MeleeNpc's namespace, where its declaration is)
// OG-537: a crew pedestrian as the OG-350 Character vehicle transitions read it (retail_character_vehicle.h, checked
// against the original under unicorn): Character::getOutOfVehicle 0x2f4ead and Character::exitVehicle 0x2f6001 run as
// retailCharacterGetOutOfVehicle / retailCharacterExitVehicle over these rows (one implementation of their order of
// calls and stores). `car` is the Character +188 Vehicle (NULL: +188 NULL). The rows neither body reaches for a crew NPC
// (+289 markExit's addAI / attackTarget, the player driving the crew's car, the door, enter and hijack paths) throw.
class CityCrewTransition final : public RetailCharacterVehicleTransition {
public:
    CityCrewTransition(CityCharacterBodies::Entry& e, MeleeNpc& n, std::shared_ptr<CityVehiclePhysics> car)
        : e(e), n(n), npc(cityPedestrianNeed(e, "a Character vehicle transition")), pose(*e.pose()), car(std::move(car))
    {
    }

    Object self() override { return meleeToken(npc.melee); }
    std::uint32_t& flags240() override { return npc.melee.movementFlags; }
    void setExitPending(bool value) override { npc.word256 = value; }
    bool exitMark() override { return npc.exitMark289; }
    void setExitMark() override { npc.exitMark289 = true; }
    void removeCollisions() override { body().removeCollisions(); }
    void resetCollisions() override { body().resetCollisions(); }
    // PhysicAttributes::SetPhysicInfo(the car's PhysicInfo[0], 0): the car's selected ground triangle. CityRender's pose
    // keeps a CityTerrain ground triangle (initInVehicle took the one under the car), from which the seat placement's
    // groundContact (cityCrewPlace) finds the ground under the seat. OG-686: without one (no ground within reach of the
    // car when the crew was made), the car's own selected triangle, as the original copies; a car that has selected none
    // gives none (0x31eb15 tests nothing), and the pose stays without one.
    void copyVehiclePhysicInfo() override
    {
        if (pose.groundTriangle) return;
        if (const auto selected = vehicle().groundTriangle())
            pose.groundTriangle = cityGroundIndexOf(*e.owner->terrain, *selected, "PhysicAttributes::SetPhysicInfo 0x0031eb15");
    }
    // The NPC's scene node: CityRender poses a yaw at the pose position (its absolute Z axis is +Z).
    RetailSceneMatrix sceneAbsolute() override
    {
        auto m = meleeMatrix(meleeRotation(pose.yaw));
        m[12] = pose.position[0];
        m[13] = pose.position[1];
        m[14] = pose.position[2];
        return m;
    }
    void sceneSetRotation(const Quaternion& rotation) override { pose.yaw = meleeYaw(rotation); }
    Quaternion getRotation() override { return meleeRotation(pose.yaw); }
    void setRotation(const Quaternion& rotation) override { pose.yaw = meleeYaw(rotation); }
    // b2Body::SetXForm(x / 100, y / 100, angle) of the collision body: the pose and body at that x / y on the ground
    // under it (CityRender's character body has no angle; every caller here passes 0).
    void setBodyXForm(float x, float y, float) override { cityCrewPlace(e, pose, {x * 100.f, y * 100.f, 0.f}); }
    void setTargetToVehicle() override { n.npcSetTargetCar(vehicle().vehicle()); } // OG-686: vt+0xdc NPC::SetTarget
    void clearVehicle() override { cityCrewSetVehicleNull(npc); } // vt+0xb8 setVehicle(NULL) 0x2f14ad
    std::int32_t specificAnimation(std::int32_t id) override { return n.combatSpecificAnimation(id); }
    std::int32_t driverBehavior() override { return n.npcDriverBehavior(); } // OG-686: Character +240
    std::int32_t category(Object object) override
    {
        if (object != self()) meleeUnported("Character::exitVehicle's +289 target s_type (no crew has markExit)");
        return n.combatCategory();
    }
    std::int32_t category428() override { return n.combatCategory428(); }
    Object target260() override { meleeUnported("Character::exitVehicle's +289 target (no crew has markExit)"); }
    Object vehicleDriverOf(Object) override { meleeUnported("Character::exitVehicle's +289 target driver"); }
    // AIManager::removeAI 0x3407e5 (the crew NPC has no controller before it: nothing to remove) and addAI 0x340455: the
    // CopController of the +428 3 crew (CityPlayback::addPedestrianAi, which keeps the crew's AIManager NPC).
    void removeAi() override
    {
        if (playback().pedestrianAi)
            if (const auto found = playback().pedestrianAi->npcs.find(slot()); found != playback().pedestrianAi->npcs.end())
                playback().aiManager()->manager().removeAI(*found->second);
    }
    void addAi(std::int32_t state) override
    {
        playback().addPedestrianAi(*e.owner->opening, *e.owner->terrain, slot(), static_cast<uint32_t>(state));
        ++playback().crewCopControllers;
    }
    void attackTarget(Object) override { meleeUnported("Character::exitVehicle's +289 attackTarget (no crew has markExit)"); }
    void raiseNpcEvent(std::int32_t state) override { n.raiseNpcEvent(state, n.combatSelf()); }

    bool setAnimation(Object character, std::int32_t id, float speed, bool loop, bool rootMotion, bool directional) override
    {
        if (character != self()) meleeUnported("Character::setAnimation of another Character from a crew transition");
        return n.combatSetAnimation(id, speed, loop, rootMotion, directional);
    }
    bool isPlayer(Object character) override { return character && character == n.playerObject(); }
    Object player() override { meleeUnported("PlayerTest::GetPlayer of Character::openVehicleDoor (a crew pedestrian)"); }
    // Character::show 0x2f4659 of a non-player NPC: +4 |= 2 and the scene node shown (not drawn while hidden); in a car
    // (+188) SetPosition(the car's), the seat rotation and the body at the seat point of the door its +696 driver word
    // selects (this: the left one, else the right one with GetRight negated: retailCharacterSeatPosition); then
    // objectList Remove and GameObjectManager::Add(this, 0). The crew is the list-0 object spawnNPCInVehicle added last in
    // this same CopVehicleController::onEvent, so the re-add keeps its place (CityRender's list-0 order is unchanged).
    void show(Object character) override
    {
        if (character != self()) meleeUnported("Character::show of another Character from a crew transition");
        npc.hidden = false;
        if (!car) return;
        const bool driving = car->vehicle().driverObject() == self();
        const auto frame = car->seatFrame(driving);
        pose.yaw = meleeYaw(retailCharacterSeatRotation(frame.absolute));
        cityCrewSeat(e, pose, frame, driving);
    }
    // Character::positionInVehicle 0x2f4a79 of a non-player NPC: the right seat sets the seat rotation first (the left
    // keeps it); the body at the side's seat point (no SetPosition: that is the Player's branch).
    void positionInVehicle(Object character, bool left) override
    {
        if (character != self()) meleeUnported("Character::positionInVehicle of another Character from a crew transition");
        const auto frame = vehicle().seatFrame(left);
        if (!left) pose.yaw = meleeYaw(retailCharacterSeatRotation(frame.absolute));
        cityCrewSeat(e, pose, frame, left);
    }
    void stopDriving(Object, std::int32_t, bool) override { meleeUnported("PlayerTest::stopDriving (a crew pedestrian)"); }

    void lockControls() override { meleeUnported("CControlManager::lock (a crew pedestrian)"); }
    void unlockControls() override
    {
        meleeUnported("CControlManager::unlock of Character::exitVehicle (the player driving the crew's car)");
    }
    std::int32_t lrand48() override { return n.combatRand48(); }              // OG-686: Character::hijacked's
    void playSound(std::int32_t id) override { n.combatPlaySound(id); } // OG-686: Character::hijacked's

    bool hasVehicle() override { return bool(car); }
    Object vehicleObject() override { meleeUnported("Character +188 as a LevelObject (a crew pedestrian)"); }
    bool isDoorClosed(bool) override { meleeUnported("Vehicle::isDoorClosed 0x307e79 (a crew pedestrian)"); }
    bool isDoorOpened(bool) override { meleeUnported("Vehicle::isDoorOpened 0x307e59 (a crew pedestrian)"); }
    void openDoor(bool) override { meleeUnported("Vehicle::openDoor 0x313a7d (a crew pedestrian)"); }
    // Vehicle::openDoorFromInside 0x3139f9 (the door's closed word, toggleInterior, enableSkinning, backface culling,
    // setDoorAnim("car_exit_car") on the door animator +760 / +764 and door sound 122; the clip's end closes the door
    // again with sound 113). OG-546: the car's own doors; a world without door animators counts the call instead.
    void openDoorFromInside(bool left) override
    {
        if (!vehicle().hasDoorAnimators()) {
            ++playback().crewDoorsUnanimated;
            return;
        }
        vehicle().vehicle().openDoorFromInside(left);
        if (!vehicle().inWorldFrame()) n.combatPlaySound(122);
    }
    void closeDoor(bool) override { meleeUnported("Vehicle::closeDoor 0x30a58d (a crew pedestrian)"); }
    void immobilize() override { vehicle().vehicle().immobilize(); }
    void mobilize() override { vehicle().vehicle().mobilize(); }
    bool immobilized() override { return vehicle().vehicle().state().immobilized; }
    std::uint32_t& flags344() override { return vehicle().vehicle().aiFlags(); }
    Object driver() override { return const_cast<Object>(vehicle().vehicle().driverObject()); }
    void setDriver(Object character) override
    {
        if (character) meleeUnported("Vehicle::setDriver of a Character from a crew transition");
        vehicle().vehicle().setDriver(nullptr, nullptr);
    }
    bool isLowVehicle() override { return vehicle().vehicle().isLowVehicle(); }
    float entryAnimationScale() override { meleeUnported("Vehicle +308 (a crew pedestrian)"); }
    float doorAnimationScale() override { return vehicle().vehicle().tuning().doorAnimationScale; }
    void hideHighlight() override { vehicle().vehicle().showHighlight(-1); }
    void stop() override { meleeUnported("Vehicle::Stop (a crew pedestrian)"); }
    RetailSceneMatrix doorAbsolute(bool left) override { return vehicle().seatFrame(left).door; }

private:
    CityPlayback& playback() { return *e.owner->playback; }
    size_t slot() const { return *e.pedestrian; }
    CityCharacterBody& body()
    {
        if (!e.body) throw std::logic_error("OG-537: a crew pedestrian without its collision body (Character +180).");
        return *e.body;
    }
    CityVehiclePhysics& vehicle()
    {
        if (!car) throw std::logic_error("OG-537: a Character +188 row with +188 NULL (original NULL dereference).");
        return *car;
    }
    CityCharacterBodies::Entry& e;
    MeleeNpc& n;
    CityPedestrianNpc& npc;
    CityPlayerPose& pose;
    std::shared_ptr<CityVehiclePhysics> car;
};
} // namespace

// Character::getOutOfVehicle 0x2f4ead (CopVehicleController::onEvent's (true, false)): retailCharacterGetOutOfVehicle.
void cityPedestrianGetOutOfVehicle(CityCharacterBodies::Entry& e, bool left, bool markExit)
{
    auto& npc = cityPedestrianNeed(e, "Character::getOutOfVehicle");
    auto car = npc.inVehicle ? cityCrewVehicle(npc, "Character::getOutOfVehicle") : nullptr;
    auto n = cityPedestrianMelee(e, cityPedestrianBody(e, "Character::getOutOfVehicle"));
    CityCrewTransition transition(e, n, car);
    retailCharacterGetOutOfVehicle(transition, left, markExit);
    if (car) ++e.owner->playback->crewGetOuts;
}

namespace { // (MeleeNpc's namespace, where the declaration is)
// Character::exitVehicle 0x2f6001 (the exit clip's end): retailCharacterExitVehicle.
void cityPedestrianExitVehicle(MeleeNpc& n, bool left)
{
    auto& playback = n.playback;
    const auto slot = *n.self.pedestrian;
    if (!playback.characterBodies || !playback.characterBodies->pedestrians.count(slot))
        throw std::logic_error("OG-537: Character::exitVehicle of a pedestrian without its body entry.");
    auto& e = *playback.characterBodies->pedestrians.at(slot);
    auto& npc = cityPedestrianNeed(e, "Character::exitVehicle");
    // OG-621: a car despawned during the exit clip already stored +188 = NULL (its OnDespawn's cleanTargets 0x30a4e8), so
    // exitVehicle takes its +188 NULL path (0x2f6018: no car words; positionAtDoor 0x2f3820 returns before the door).
    auto car = npc.inVehicle ? cityCrewVehicle(npc, "Character::exitVehicle 0x2f6010's +188") : nullptr;
    CityCrewTransition transition(e, n, car);
    retailCharacterExitVehicle(transition, left);
    ++playback.crewExitVehicles;
}

// Character::hijacked 0x2f64b9 (the thrown-out clip's end): retailCharacterHijacked.
void cityPedestrianHijacked(MeleeNpc& n)
{
    auto& playback = n.playback;
    const auto slot = *n.self.pedestrian;
    if (!playback.characterBodies || !playback.characterBodies->pedestrians.count(slot))
        throw std::logic_error("OG-686: Character::hijacked of a pedestrian without its body entry.");
    auto& e = *playback.characterBodies->pedestrians.at(slot);
    auto& npc = cityPedestrianNeed(e, "Character::hijacked");
    // A car despawned during the clip stored +188 = NULL (Vehicle::cleanTargets 0x30a4e8).
    CityCrewTransition transition(e, n, npc.inVehicle ? cityCrewVehicle(npc, "Character::hijacked") : nullptr);
    retailCharacterHijacked(transition);
    ++playback.driversHijacked;
}

// ---------------------------------------------------------------- OG-595: an NPC pulls a driver out (WANTED.md "OG-595")
// The body entry of a CityRender NPC (a SpawnPoint pedestrian, a fight NPC, the payphone attacker); NULL: none.
CityCharacterBodies::Entry* cityNpcEntry(CityPlayback& playback, const MeleeBody& self)
{
    auto* bodies = playback.characterBodies.get();
    if (!bodies || self.player) return nullptr;
    if (self.pedestrian) {
        const auto found = bodies->pedestrians.find(*self.pedestrian);
        return found != bodies->pedestrians.end() ? found->second.get() : nullptr;
    }
    return bodies->find(self.melee == &playback.payphoneMelee ? "payphone:" + self.name : self.name);
}

// Character +236 0x400 with a vehicle, of an NPC by its melee body's name.
bool cityNpcRides(CityPlayback& playback, const std::string& name)
{
    if (auto* bodies = playback.characterBodies.get())
        for (auto& [slot, e] : bodies->pedestrians)
            if (e->name == name)
                if (const auto found = cityPedestrianSlot(*e); found.npc)
                    return found.npc->inVehicle && (found.npc->melee.movementFlags & 0x400u);
    return false; // a fight NPC rides no car
}

// NPC::Update's start on the way to a car: 0x2ffe34..0x2ffe7e, +356 0x2000 without a target in a car (none, the player or a
// Character that does not ride, a car without a driver): the bit goes and EvNPC 13 is raised; then Character::
// CheckDestination 0x2f2135 (0x2ffebc: with +356 0x2800 in a cinematic too) writes the way around what stands before it.
void cityNpcBeforeUpdate(MeleeNpc& n)
{
    auto& melee = *n.self.melee;
    auto& playback = n.playback;
    if (melee.flags356 & 0x2000u) {
        const auto target = n.combatTarget();
        bool rides = false;
        if (target && (target == n.playerObject() || n.isPlayerVehicle(target)))
            rides = playback.playerSeatedInHeldCar();
        else if (const auto car = n.carObject(target); car && car->live)
            rides = car->live == cityPlayerHeldVehicle(playback) ? playback.playerSeatedInHeldCar() || playback.vehicleDriverSlot(*car->live)
                                                                 : car->live->driverObject() != nullptr;
        else if (target && !car)
            rides = cityNpcRides(playback, n.need(target).name);
        if (!rides) {
            melee.flags356 &= ~0x2000u;
            n.raiseNpcEvent(13, n.combatSelf());
        }
    }
    if (!(melee.flags356 & 0x2800u)) {
        melee.adjustedDestination.reset();
        return;
    }
    if (auto* body = cityCharacterBodyOf(playback, n.self)) {
        std::array<float, 3> adjusted{};
        body->checkDestination(n.self.pose->position, melee.destination, adjusted);
        melee.adjustedDestination = adjusted;
    }
}

// The CityRender NPC as the shared approach bodies (retail_npc.h) read it.
class CityNpcVehicleApproach final : public RetailNpcVehicleApproach {
public:
    explicit CityNpcVehicleApproach(MeleeNpc& npc) : n(npc) {}
    static std::shared_ptr<RetailNpcVehicle> view(const std::shared_ptr<CityVehiclePhysics>& car)
    {
        return car ? std::make_shared<RetailWorldNpcVehicle>(car->vehicle(), car->vehicleIdentity()) : nullptr;
    }
    bool isDead() override { return n.combatIsDead(); }
    std::uint32_t& flags356() override { return n.self.melee->flags356; }
    std::shared_ptr<RetailNpcVehicle> vehicle() override { return view(n.self.melee->approachVehicle.lock()); }
    bool vehicleIs(const std::shared_ptr<RetailNpcVehicle>& value) override
    {
        const auto car = n.self.melee->approachVehicle.lock();
        return (car ? &car->vehicle() : nullptr) == (value ? &vehicleOf(*value) : nullptr);
    }
    void setVehicle(const std::shared_ptr<RetailNpcVehicle>& value) override
    {
        n.self.melee->approachVehicle = n.terrain.heightmap->vehicleWorld().physicsOf(vehicleOf(*value));
    }
    void clearVehicleField() override { n.self.melee->approachVehicle.reset(); }
    const void* entryDoor() override { return n.self.melee->entryDoor; }
    void setEntryDoor(const void* door) override { n.self.melee->entryDoor = door; }
    void setDestination(const Point& p, std::int32_t limit) override { n.npcSetDestination(p, limit); }
    Point adjustedDestination() override
    {
        // Before the first CheckDestination on this way (cityNpcBeforeUpdate) the destination itself.
        return n.self.melee->adjustedDestination.value_or(n.self.melee->destination);
    }
    void runToLocation(const Point& p) override { n.npcCharacterRunToLocation(p); }
    void walkToLocation(const Point& p) override { n.npcCharacterWalkToLocation(p); }
    Point position() override { return n.combatPosition(); }
    void setPosition(const Point& p) override { cityCrewPlace(entry(), *n.self.pose, p); }
    void goToVehicle(const std::shared_ptr<RetailNpcVehicle>& v, bool left, bool run, bool force, bool flag) override
    {
        retailNpcGoToVehicle(*this, v, left, run, force, flag);
    }
    void enterVehicle(bool left, bool getIn, bool waitForDoor) override;

private:
    static RetailVehicle& vehicleOf(RetailNpcVehicle& view) { return static_cast<RetailWorldNpcVehicle&>(view).vehicle(); }
    CityCharacterBodies::Entry& entry()
    {
        auto* e = cityNpcEntry(n.playback, n.self);
        if (!e) throw std::logic_error("OG-595: an NPC at a car door without its body entry.");
        return *e;
    }
    MeleeNpc& n;
};

// The same NPC as Character::enterVehicle 0x2f50c9 (without getIn), openVehicleDoor 0x2f4fed and throwOutDriver 0x2f4cf9
// read it (retail_character_vehicle.h, checked against the original). The rows of the other transitions throw.
class CityPullerTransition final : public RetailCharacterVehicleTransition {
public:
    CityPullerTransition(MeleeNpc& n, CityCharacterBodies::Entry& e, std::shared_ptr<CityVehiclePhysics> car)
        : n(n), e(e), playback(n.playback), melee(*n.self.melee), pose(*n.self.pose), car(std::move(car))
    {
    }
    bool lockedControls = false; // this transition called CControlManager::lock

    Object self() override { return meleeToken(melee); }
    std::uint32_t& flags240() override { return melee.movementFlags; }
    void copyVehiclePhysicInfo() override // PhysicAttributes::SetPhysicInfo 0x31eb15, as CityCrewTransition's
    {
        if (pose.groundTriangle) return;
        if (const auto selected = vehicle().groundTriangle())
            pose.groundTriangle = cityGroundIndexOf(*e.owner->terrain, *selected, "PhysicAttributes::SetPhysicInfo 0x0031eb15");
    }
    void sceneSetRotation(const Quaternion& rotation) override { pose.yaw = meleeYaw(rotation); }
    void setBodyXForm(float x, float y, float) override { cityCrewPlace(e, pose, {x * 100.f, y * 100.f, 0.f}); }
    bool setAnimation(Object character, std::int32_t id, float speed, bool loop, bool rootMotion, bool directional) override
    {
        if (character == self()) return n.combatSetAnimation(id, speed, loop, rootMotion, directional);
        playback.pedestrianSetAnimation(driverSlot(character), id, speed, loop, rootMotion, directional);
        return true;
    }
    bool isPlayer(Object character) override { return character && character == n.playerObject(); }
    Object player() override { return n.playerObject(); }
    void show(Object character) override
    {
        // The player is drawn in the seat from the car's pose; showing him is all that is left (CityVehiclePose::driverShown).
        if (isPlayer(character)) playback.vehicle->driverShown = true;
        else if (character != self()) playback.pedestrianShow(driverSlot(character));
        // The puller himself (throwOutDriver from the right door): visible, at the seat positionInVehicle gave him.
    }
    void positionInVehicle(Object character, bool left) override
    {
        if (isPlayer(character)) return; // CityRender's seated player follows the car's driver seat already
        if (character != self()) return playback.pedestrianPositionInVehicle(driverSlot(character), left);
        const auto frame = vehicle().seatFrame(left);
        if (!left) pose.yaw = meleeYaw(retailCharacterSeatRotation(frame.absolute));
        cityCrewSeat(e, pose, frame, left);
    }
    // PlayerTest::stopDriving 0x304701(14, true). CityRender's seat is left first: the EvPlayer 10 it raises reaches the
    // controllers with the player on foot (+0xf0 0x400 cleared at 0x3047ee before the raise).
    void stopDriving(Object, std::int32_t state, bool left) override
    {
        const auto frame = vehicle().seatFrame(left);
        const auto* scene = vehicle().vehicle().sceneNode();
        if (!scene) throw std::logic_error("OG-595: PlayerTest::stopDriving's vehicle rotation without the car's scene.");
        const auto yaw = cityPlayerSceneYaw(retailPlayerSceneRotationFromVehicle(scene->root().rotation()));
        playback.driverPulls.clear(); // finishedStopDriving 0x301df9 unlocks and mobilizes from here on
        playback.placeThrownOutPlayer(n.terrain,
                                      retailCharacterSeatPosition(left, frame.low, {frame.door[12], frame.door[13], frame.door[14]},
                                                                  frame.right, frame.front),
                                      yaw);
        ++playback.playerThrowOuts;
        playback.playerStopDriving(state, left);
        playback.controlLock(); // 0x3047c6
    }
    void lockControls() override
    {
        lockedControls = true;
        playback.controlLock();
    }
    bool hasVehicle() override { return bool(car); }
    bool isDoorClosed(bool left) override { return vehicle().vehicle().isDoorClosed(left); }
    bool isDoorOpened(bool left) override { return vehicle().vehicle().isDoorOpened(left); }
    // OG-546: Vehicle::openDoor 0x313a7d / openDoorFromInside 0x3139f9 themselves.
    void openDoor(bool left) override
    {
        vehicle().vehicle().openDoor(left);
        doorOpened();
    }
    void openDoorFromInside(bool left) override
    {
        vehicle().vehicle().openDoorFromInside(left);
        doorOpened();
    }
    void immobilize() override
    {
        vehicle().vehicle().immobilize();
        if (held()) playback.vehicle->speed = 0;
    }
    bool immobilized() override { return vehicle().vehicle().state().immobilized; }
    // Vehicle +696. The player sits in the car CityRender drives while its seat and +0xf0 0x400 say so (the driver word of
    // that car follows them only in CityPlayback::drive); any other driver is an NPC in a SpawnPoint slot.
    Object driver() override
    {
        if (held() && playback.vehicle->occupied && (!playback.playerInVehicleFlag || playback.playerInVehicleFlag()))
            return n.playerObject();
        return playback.vehicleDriverSlot(vehicle().vehicle()) ? const_cast<Object>(vehicle().vehicle().driverObject()) : nullptr;
    }
    void setDriver(Object character) override
    {
        if (character && character != self()) unreached("Vehicle::setDriver of another Character");
        vehicle().vehicle().setDriver(character, character ? const_cast<RetailPhysicsOwnerState*>(&e.body->owner()) : nullptr);
        ++playback.driverThrowOuts;
    }
    bool isLowVehicle() override { return vehicle().vehicle().isLowVehicle(); }
    void stop() override
    {
        vehicle().vehicle().stop();
        if (held()) playback.vehicle->speed = 0;
    }
    RetailSceneMatrix doorAbsolute(bool left) override { return vehicle().seatFrame(left).door; }

    // ---- not reached by the three transitions above
    void setExitPending(bool) override { unreached("Character +256"); }
    bool exitMark() override { unreached("Character +289"); }
    void setExitMark() override { unreached("Character +289"); }
    void removeCollisions() override { unreached("Character::removeCollisions"); }
    void resetCollisions() override { unreached("Character::resetCollisions"); }
    RetailSceneMatrix sceneAbsolute() override { unreached("getAbsoluteTransformation"); }
    Quaternion getRotation() override { unreached("GetRotation"); }
    void setRotation(const Quaternion&) override { unreached("SetRotation"); }
    void setTargetToVehicle() override { unreached("SetTarget"); }
    void clearVehicle() override { unreached("setVehicle(NULL)"); }
    std::int32_t specificAnimation(std::int32_t) override { unreached("getSpecificAnimation"); }
    std::int32_t driverBehavior() override { unreached("Character +240"); }
    std::int32_t category(Object) override { unreached("s_type"); }
    std::int32_t category428() override { unreached("NPC +428"); }
    Object target260() override { unreached("Character +260"); }
    Object vehicleDriverOf(Object) override { unreached("the target's driver"); }
    void removeAi() override { unreached("AIManager::removeAI"); }
    void addAi(std::int32_t) override { unreached("AIManager::addAI"); }
    void attackTarget(Object) override { unreached("NPC::attackTarget"); }
    void raiseNpcEvent(std::int32_t) override { unreached("EventManager::raise"); }
    void unlockControls() override { unreached("CControlManager::unlock"); }
    std::int32_t lrand48() override { unreached("lrand48"); }
    void playSound(std::int32_t) override { unreached("playEx"); }
    Object vehicleObject() override { unreached("+188 as a LevelObject"); }
    void closeDoor(bool) override { unreached("Vehicle::closeDoor"); }
    void mobilize() override { unreached("Vehicle::mobilize"); }
    std::uint32_t& flags344() override { unreached("Vehicle +344"); }
    float entryAnimationScale() override { unreached("Vehicle +308"); }
    float doorAnimationScale() override { unreached("Vehicle +312"); }
    void hideHighlight() override { unreached("showHighlight"); }

private:
    void doorOpened()
    {
        if (!vehicle().inWorldFrame()) n.combatPlaySound(122);
        ++playback.vehicleDoorsOpened;
    }
    [[noreturn]] static void unreached(const char* row)
    {
        throw std::logic_error(std::string("OG-595: ") + row + " of an NPC that pulls a driver out.");
    }
    CityVehiclePhysics& vehicle()
    {
        if (!car) throw std::logic_error("OG-595: a Character +188 row with +188 NULL (original NULL dereference).");
        return *car;
    }
    bool held() const { return playback.vehicle && playback.vehicle->physics == car; }
    size_t driverSlot(Object character)
    {
        const auto slot = playback.vehicleDriverSlot(vehicle().vehicle());
        if (!slot || character != vehicle().vehicle().driverObject()) unreached("a Character that is no driver");
        return *slot;
    }
    MeleeNpc& n;
    CityCharacterBodies::Entry& e;
    CityPlayback& playback;
    CityMeleeState& melee;
    CityPlayerPose& pose;
    std::shared_ptr<CityVehiclePhysics> car;
};

void CityNpcVehicleApproach::enterVehicle(bool left, bool getIn, bool waitForDoor)
{
    if (getIn) meleeUnported("Character::getInVehicle 0x2f390d (an NPC that drives off: +356 0x800)");
    auto& playback = n.playback;
    const auto car = n.self.melee->approachVehicle.lock();
    if (!car) throw std::logic_error("OG-595: Character::enterVehicle 0x2f50c9 with +188 NULL.");
    CityPlayerPose& pose = *n.self.pose;
    pose.walking = false;
    const bool wasLocked = playback.controlsLocked(), wasImmobilized = car->vehicle().state().immobilized;
    CityPullerTransition transition(n, entry(), car);
    retailCharacterEnterVehicle(transition, left, getIn, waitForDoor);
    if (!transition.lockedControls) return;
    CityPlayback::DriverPull pull{n.self.name, car, !wasLocked, !wasImmobilized};
    if (!playback.driverPulls.empty()) { // a second attacker at the other door: what the first one found
        pull.locked = playback.driverPulls.front().locked;
        pull.immobilized = playback.driverPulls.front().immobilized;
    }
    playback.driverPulls.push_back(std::move(pull));
}

void cityNpcGoToVehicle(MeleeNpc& n, const std::shared_ptr<CityVehiclePhysics>& car, bool left, bool run, bool force,
                        bool flag)
{
    CityNpcVehicleApproach approach(n);
    if (car && n.self.melee->approachVehicle.lock() != car) ++n.playback.vehicleApproaches;
    retailNpcGoToVehicle(approach, CityNpcVehicleApproach::view(car), left, run, force, flag);
}

void cityNpcReapproachVehicle(MeleeNpc& n)
{
    if (!(n.self.melee->flags356 & 0x2800u)) return;
    CityNpcVehicleApproach approach(n);
    retailNpcReapproachVehicle(approach);
}

bool cityNpcArriveAtVehicle(MeleeNpc& n)
{
    if (!(n.self.melee->flags356 & 0x2800u)) return false;
    CityNpcVehicleApproach approach(n);
    return retailNpcArriveAtVehicle(approach);
}

void cityNpcThrowOutDriver(MeleeNpc& n, bool left)
{
    auto* e = cityNpcEntry(n.playback, n.self);
    if (!e) throw std::logic_error("OG-595: Character::throwOutDriver 0x2f4cf9 of an NPC without its body entry.");
    CityPullerTransition transition(n, *e, n.self.melee->approachVehicle.lock());
    retailCharacterThrowOutDriver(transition, left);
}

} // namespace

void CityPlayback::stepDriverPulls(const CityOpening& opening, const CityTerrain& terrain)
{
    if (driverPulls.empty()) return;
    if (!player || !opening.payphone) throw std::logic_error("OG-595: a driver pull without the Player.");
    MeleeNpc self(*this, opening, terrain,
                  MeleeBody{&playerCombat, &*player, &playerHealth, &openingPlayer(opening), nullptr, "Player", true});
    const auto goesOn = [&](const DriverPull& pull) {
        const auto token = self.tokenOf(pull.attacker);
        if (!token) return false; // despawned
        const auto attacker = self.need(token);
        // The door clip runs, or waits for the end of a clip that canAnimationBeInterrupted 0x2f148d keeps (a punch at the
        // arrival: Character::setAnimation stores 22 / 23 as the next one).
        const auto& clock = attacker.melee->clock;
        const auto door = [](int32_t clip) { return clip == 22 || clip == 23; };
        return *attacker.health > 0 && (attacker.melee->movementFlags & 0x100000u) &&
               (door(clock.animation) || door(clock.nextAnimation));
    };
    const auto last = driverPulls.back();
    driverPulls.erase(std::remove_if(driverPulls.begin(), driverPulls.end(),
                                     [&](const DriverPull& pull) { return !goesOn(pull); }),
                      driverPulls.end());
    if (!driverPulls.empty()) return;
    // Nobody is left to pull the player out. The seat's other ends (the exit, the jump-out, the respawn, the failure
    // screen) unlock and mobilize by themselves, a dead player's controls stay locked for the failure screen.
    const auto car = last.car.lock();
    if (!car || !vehicle || vehicle->physics != car || !vehicle->occupied || (playerInVehicleFlag && !playerInVehicleFlag()))
        return;
    if (last.immobilized) car->vehicle().mobilize();
    if (last.locked && playerHealth > 0) controlUnlock();
    ++driverPullsReleased;
}

void CityPlayback::pedestrianPositionInVehicle(size_t slot, bool left)
{
    auto& e = *characterBodies->pedestrians.at(slot);
    auto n = cityPedestrianMelee(e, cityPedestrianBody(e, "Character::positionInVehicle"));
    CityCrewTransition transition(e, n, cityCrewVehicle(cityPedestrianNeed(e, "Character::positionInVehicle"),
                                                        "Character::positionInVehicle"));
    transition.positionInVehicle(transition.self(), left);
}

void CityPlayback::pedestrianShow(size_t slot)
{
    auto& e = *characterBodies->pedestrians.at(slot);
    auto n = cityPedestrianMelee(e, cityPedestrianBody(e, "Character::show"));
    CityCrewTransition transition(e, n, cityCrewVehicle(cityPedestrianNeed(e, "Character::show"), "Character::show"));
    transition.show(transition.self());
}

void CityPlayback::pedestrianSetAnimation(size_t slot, int32_t id, float speed, bool loop, bool rootMotion,
                                          bool directional)
{
    auto& e = *characterBodies->pedestrians.at(slot);
    auto n = cityPedestrianMelee(e, cityPedestrianBody(e, "Character::setAnimation"));
    n.combatSetAnimation(id, speed, loop, rootMotion, directional);
}

std::optional<size_t> CityPlayback::vehicleDriverSlot(const RetailVehicle& car) const
{
    const auto* driver = car.driverObject();
    if (!driver || !characterBodies) return std::nullopt;
    for (const auto& [slot, e] : characterBodies->pedestrians)
        if (const auto found = cityPedestrianSlot(*e); found.npc && meleeToken(found.npc->melee) == driver) return slot;
    return std::nullopt;
}

std::optional<uint32_t> CityPlayback::pedestrianAiState(size_t slot) const
{
    return pedestrianAi ? pedestrianAi->state(slot) : std::nullopt;
}

void MeleeNpc::raiseNpcEvent(std::int32_t state, MeleeObject npc)
{
    // EventManager::raise(EvNPC(state, npc)) 0x35494d. OG-463: through the session's AIManager, so the WantedLevelManager
    // (attached first) and every EvNPC receiver get it. Without fight NPCs (no fightAi) no fight NPC raised it.
    // OG-489: a SpawnPoint pedestrian's EvNPC (notifyAttacked's 9, NPC::die's 14, setHitByCar(false)'s 21) goes through
    // the session's AIManager with or without fight NPCs (CityPlayback::AiScope: the WantedLevelManager reads its +428).
    if (npc == combatSelf() ? self.pedestrian.has_value() : need(npc).pedestrian.has_value()) {
        CityPlayback::AiScope scope(playback, opening, terrain);
        scope.manager().raise(RetailAiEvent(16, state, npc));
        return;
    }
    // OG-697: the target of a SpyTarget has no controller. His receivers are the WantedLevelManager (attached first) and,
    // while the condition lives (0x337f06, 0x338094), MissionConditionStayBetween::onEvent 0x337d5c: state 9 of the target
    // sets its +0x14, which fails the mission in the next evaluate.
    const auto subject = need(npc);
    const bool spied = subject.opponent && subject.opponent->spied;
    if (spied && !playback.fightAi) playback.fightAi = std::make_shared<CityFightAi>(playback.aiManager());
    if (!playback.fightAi) return;
    auto& ai = *playback.fightAi;
    {
        CityFightAi::ScopeGuard guard(ai, playback, opening, terrain);
        ai.owner->raise(RetailAiEvent(16, state, npc));
    }
    if (!spied || state != 9) return;
    ++playback.spiedTargetAttacks;
    playback.missionConditions.targetRemoved(subject.name);
}

void MeleeNpc::raiseNpcDeath(MeleeObject npc)
{
    CityPlayback::AiScope scope(playback, opening, terrain);
    scope.manager().raise(RetailAiEvent(17, 0, npc));
}

void MeleeNpc::npcCharacterDie(bool animate)
{
    struct Victim final : RetailCharacterDieVictim {
        MeleeNpc& n;
        explicit Victim(MeleeNpc& npc) : n(npc) {}
        // Character +264: no CityPlayback NPC follows a Character (no Character::setFollow on this path).
        void clearFollow() override {}
        bool isPlayer() override { return n.self.player; }
        // Lock::getInstance()->target (Lock +4): _SetTarget (0x3012d2) sets it with PlayerTest +0x108, so it names the
        // player's lock (CityPlayback::locoLockTarget, a fight opponent's name) until this die.
        bool lockTargetsSelf() override { return n.playback.locoLockTarget && *n.playback.locoLockTarget == n.self.name; }
        // OG-507: Character::die 0x2f2e9c..0x2f2eae calls Lock::setTarget(NULL) 0x2fd205 only: Lock +4 and its billboard
        // (CityRender has none, cityCameraDoubleTap). PlayerTest +0x108 (locoLockTarget) is not cleared: it stays until
        // PlayerTest::Update's lock block (updatePlayerLock), which runs onObjectKilled for the dead target first. Lock
        // +4's CityRender reader is LevelObject::CastRay's lock test (meleeRayWorld): lockTargetDied hides the lock there.
        void clearLockTarget() override { n.playback.lockTargetDied = n.self.name; }
        std::int32_t currentAnimation() override { return n.self.melee->clock.animation; }
        std::uint32_t& movementFlags() override { return n.self.melee->movementFlags; }
        void setAnimation(std::int32_t id) override { meleeSetAnimation(n.self, id, 1.f, false, false, false); }
        // Character::showBloodPuddle 0x2f2cd9 parents the puddle to the Character's scene at (0, 0, -13): the shadow
        // node's absolute position is unread (RetailWorldNpcHost::showBloodPuddle's argument).
        RetailActorHeadingPoint shadowAbsolutePosition() override { return n.self.pose->position; }
        void showBloodPuddle(const RetailActorHeadingPoint&) override
        {
            if (n.characterGlobals.bloodOn) { // b_isBloodOn (.data 1)
                // OG-490: the grab, SetMaterialFlag, addChild, setVisible, setLoop(false) and setPosition are the
                // renderer's puddle pool's (CityItemDrops::showBloodPuddle).
                if (!n.playback.itemDrops)
                    throw std::logic_error("OG-490: Character::showBloodPuddle 0x2f2cd9 with no CityRender item world "
                                           "bound (CityPlayback::itemDrops).");
                n.playback.itemDrops->showBloodPuddle(n.self.melee->bloodPuddleNode);
                n.self.melee->bloodPuddle = true;
            }
            n.self.melee->shadowHidden = true; // shadowNode->setVisible(false)
        }
        // OG-565: Character::removeBloodPuddle 0x2f172d, which Character::die runs for the player only (0x2f2de6): with
        // b_isBloodOn and a puddle, setVisible(false), the parent's removeChild, Character +bloodPuddle = 0 (the pooled
        // scene is not returned: CityItemDrops::removeBloodPuddle). The shadow showBloodPuddle hid stays hidden.
        void removeBloodPuddle() override
        {
            if (!n.characterGlobals.bloodOn || !n.self.melee->bloodPuddleNode) return;
            if (!n.playback.itemDrops)
                throw std::logic_error("OG-565: Character::removeBloodPuddle 0x2f172d with no CityRender item world bound "
                                       "(CityPlayback::itemDrops).");
            n.playback.itemDrops->removeBloodPuddle(n.self.melee->bloodPuddleNode);
            n.self.melee->bloodPuddleNode = nullptr;
            n.self.melee->bloodPuddle = false;
        }
        void recordDeath() override
        {
            // OG-565: AchievementManager::recordDeath 0x345ba5's Character::isPlayer branch (0x345bb6 -> 0x345bfc):
            // incrementStat(5, 1) and nothing else.
            if (n.self.player) {
                if (!n.playback.recordPlayerDeath)
                    throw std::logic_error("OG-565: AchievementManager::recordDeath of the player without the renderer's "
                                           "AchievementManager.");
                n.playback.recordPlayerDeath();
                return;
            }
            // AchievementManager::recordDeath 0x345ba5: an NPC's +428, and NPC::isCop for 5 and 6 only (0x345bd8).
            if (!n.playback.recordNpcDeath)
                throw std::logic_error("OG-489: AchievementManager::recordDeath without the renderer's AchievementManager.");
            const auto category = n.record().fields[0];
            // OG-487: a fight NPC's GetMetatype is its name's metatype (CityActor::npcMetatype).
            const auto isCop = [&] { return retailNpcIsCopMetatype(n.npcMetatype()); };
            const bool cop = (category == 5 || category == 6) && isCop();
            n.playback.recordNpcDeath(category, cop);
        }
    } victim{*this};
    retailCharacterDie(victim, animate);
    if (self.pedestrian) ++playback.pedestrianDeaths;
    else if (!self.player) ++playback.fightNpcDeaths; // OG-487
}

std::shared_ptr<CityAiManager> CityPlayback::aiManager()
{
    if (!ai) ai = std::make_shared<CityAiManager>(); // AIManager::getInstance 0x2dbae9's first call
    return ai;
}

struct CityPlayback::AiScope::FightScope {
    CityFightAi::ScopeGuard guard;
};

CityPlayback::AiScope::AiScope(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain)
    : held(playback.aiManager()), player(std::make_unique<CityPlaybackAiPlayer>(playback)),
      scope(std::make_unique<CityAiManager::PlayerScope>(*held, *player)), fight(playback.fightAi)
{
    if (fight) fightScope.reset(new FightScope{{*fight, playback, opening, terrain}});
    // OG-501: the pedestrians' controllers reach their NPCs through this playback's body entries.
    if (playback.pedestrianAi && playback.characterBodies) playback.pedestrianAi->bodies = playback.characterBodies;
}

CityPlayback::AiScope::~AiScope()
{
    fightScope.reset();
    scope.reset();
}

void CityPlayback::raisePlayerEvent(const CityOpening& opening, const CityTerrain& terrain, int32_t state)
{
    AiScope scope(*this, opening, terrain);
    scope.manager().raise(RetailAiEvent(22, state, nullptr)); // EvPlayer {22, +8 = state}
}

void CityPlayback::bindAiWorld(const CityTerrain& terrain)
{
    if (!terrain.heightmap) return; // no vehicle world (no retail heightmap): no CityRender car has a Vehicle
    terrain.heightmap->vehicleWorld().bindAi(aiManager());
}

std::optional<uint32_t> CityPlayback::fightAiState(std::string_view name) const
{
    return fightAi ? fightAi->state(name) : std::nullopt;
}

CityPlayback CityPlayback::detachedCopy() const
{
    CityPlayback copy = *this;
    if (ai) {
        // OG-469: the vehicle controllers (the AI traffic, the rival, the Cooper) stay with this playback's manager and
        // its vehicle world: the copy's fresh manager has none, and binding it to that world while they exist throws
        // (CityVehicleWorld::bindAi), so the copy cannot step those cars.
        // OG-501: the SpawnPoint pedestrians' controllers stay with this playback's manager too: the copy has no
        // pedestrian bodies (characterBodies below), so no EvNPC of the copy has a pedestrian subject.
        for (const auto& controller : ai->manager().npcControllers())
            if (!pedestrianAi || !pedestrianAi->controls(*controller))
                throw std::logic_error("CityPlayback::detachedCopy: the AIManager holds an NPC controller (not copyable).");
        // OG-463: an AIManager of its own without controllers (EvNPC 16 then reaches only its WantedLevelManager
        // forwarder, which the copy leaves unbound: the copy's raises cannot reach this playback's WantedLevelManager).
        copy.fightAi.reset();
        copy.pedestrianAi.reset();
        copy.ai = std::make_shared<CityAiManager>();
        if (fightAi) copy.fightAi = std::make_shared<CityFightAi>(copy.ai);
    }
    // OG-438 review: nor the BulletTraceManager (not copyable) and the renderer's impact scenes (OG-431
    // bulletTraceView): the copy's first armed shot creates its own manager, so its shots and its OnAnimate
    // cannot reach this playback's traces or CityRender's CityCombatDraw.
    copy.bloodSplashRecord.reset(); // OG-668
    copy.bulletTraces.reset();
    copy.bulletTraceView = nullptr;
    // OG-490 review: nor the renderer's item world (CityItemDrops): a copy's NPC::die must not create Items or grab
    // puddles in this playback's world (it throws instead, as an unbound item world does).
    copy.itemDrops = nullptr;
    // OG-496: nor the renderer's WeaponManager: a copy's player attacks with Fists and cannot reach this playback's
    // Weapons or their scene host.
    copy.playerArmory = nullptr;
    // OG-485: nor the Characters' bodies (they stay this playback's, in its vehicle world).
    copy.characterBodies.reset();
    return copy;
}

void CityPlayback::clearFightOpponents()
{
    locoOpponents.clear();
    // ~CityFightAi runs AIManager::removeAI 0x3407e5 of every fight NPC once the last playback sharing it lets go
    // (OG-463: the session's AIManager stays, with any VehicleController of the CityRender cars).
    fightAi.reset();
}

// OG-423: opcode 46 0x33ac02 (Script::executeCommand): GameObjectManager::GetFirst(0) 0x314ff5, and for every object of
// s_type 5 whose NPC +424 is 2 or 1 (no isEnabled test) vt+0x98 setNextAnimation(-1, 1, 0, 0, 0) then
// NPC::attackTarget(NULL) 0x2fe339 (bl at 0x33ac68): equipWeapon(false, false), acquireTarget (getAttackableTarget
// when the NPC has no target), SetTarget, and +356 |= 0x40 (0x800000 cleared, +452 = 0) unless 0x40 was set. The
// opponents go in name order (GameObjectManager's list order is not modelled). A disabled opponent is skipped: it
// is not in list 0 (LevelObject::disable 0x316e81 moves the object to list 2, Add(object, 2) at 0x316eda;
// LevelObject::enable 0x316f55 adds it back to list 0), so the walk never reaches it.
// The payphone attacker (script 17, which has no opcode 46) is not visited.
void CityPlayback::factionsAttack(const CityOpening& opening, const CityTerrain& terrain)
{
    for (auto& [name, opponent] : locoOpponents) {
        if (opponent.disabled) continue;
        const auto* actor = meleeActorNamed(opening, name);
        if (!actor || !actor->npcRecord)
            throw std::logic_error("Opcode 46: the fight NPC " + name + " has no NPC record.");
        const auto faction = opponent.faction ? *opponent.faction : actor->npcRecord->fields[4];
        if (faction != 2 && faction != 1) continue;
        opponent.melee.clock.nextAnimation = -1;
        MeleeBody body{&opponent.melee, &opponent.pose, &opponent.health, actor, &opponent, name, false};
        meleeAttackTarget(*this, opening, terrain, body, std::nullopt);
        opponent.attacking = true;
        opponent.melee.attackIssued = true;
    }
}

bool cityCarHitClipShown(int32_t health, const CityMeleeState& melee)
{
    return health > 0 ? (melee.flags356 & 0x400u) != 0 : (melee.movementFlags & 0x6000u) != 0;
}

// The clip and time a melee clock shows (the held last clip while down); no clip before its first selection.
std::pair<const CityAnimationClip*, double> cityMeleeClip(const CityActor& actor, const CityMeleeState& melee)
{
    const auto animation = melee.clock.animation != -1 ? melee.clock.animation : melee.lastAnimation;
    const auto clip = actor.combatClips.find(animation);
    if (animation == -1 || clip == actor.combatClips.end()) return {nullptr, 0};
    const double duration = clip->second.durationMs;
    if (melee.clock.animation == -1) return {&clip->second, duration};
    return {&clip->second, melee.clock.loop ? std::fmod(double(melee.clock.cursor), duration)
                                            : std::min(double(melee.clock.cursor), duration)};
}

std::vector<CityBulletTraceRecord> cityBulletTraces(const CityPlayback& playback)
{
    std::vector<CityBulletTraceRecord> result;
    if (!playback.bulletTraces) return result;
    const auto& manager = playback.bulletTraces->manager;
    for (int32_t i = 0; i < manager.active(); ++i) {
        const auto& trace = manager.traces()[size_t(i)];
        result.push_back({trace.start, trace.target, trace.showImpact});
    }
    return result;
}

bool cityRenderBulletTraces(CityPlayback& playback)
{
    if (!playback.bulletTraces) return false; // GS3DStuff::s_bulletManager before the first armed shot: nothing active
    auto& traces = *playback.bulletTraces;
    traces.view = playback.bulletTraceView;
    // OnRegisterSceneNode 0x2f035d: registers pass 6 only while activeTraces > 0, with automatic culling off around
    // the call; drawAll's transparent list then renders it.
    bool registered = false;
    struct Registration final : RetailBulletTraceSceneNode {
        std::int32_t& culling;
        bool& registered;
        Registration(std::int32_t& word, bool& flag) : culling(word), registered(flag) {}
        std::int32_t automaticCulling() override { return culling; }
        void setAutomaticCulling(std::int32_t value) override { culling = value; }
        void registerNodeForRendering(const void*, const void*, std::int32_t pass) override
        {
            if (pass != 6) throw std::logic_error("BulletTraceManager::OnRegisterSceneNode outside pass 6.");
            registered = true;
        }
    } registration(traces.culling, registered);
    traces.manager.onRegisterSceneNode(registration);
    if (!registered) return false;
    traces.manager.render(); // BulletTraceManager::render 0x2f09c5
    return true;
}

bool CityPlayback::playerReactionLocked() const
{
    const auto animation = playerCombat.clock.animation;
    return animation != -1 && !retailAnimationCanBeInterrupted(animation);
}

bool CityPlayback::playerStickAccepted() const
{
    // OG-504: and only with COnFootControlHandler active (the SniperControlHandler's stick handlers are empty).
    return attackControl.stickEnabled && !controlsLocked() && !playerReactionLocked() && !sniperHandlerActive();
}

CityStickEvents cityStickEvents(bool active, bool held, bool& wasHeld)
{
    CityStickEvents events;
    events.moved = active && held;
    events.released = active && !held && wasHeld;
    wasHeld = events.moved;
    return events;
}

bool CityPlayback::controlsLocked() const
{
    return controlLockWord;
}

bool CityPlayback::carButtonAccepted() const
{
    // OG-504: SniperControlHandler::onEvent 0x32f391 takes only the attack and exit sight buttons.
    return !controlsLocked() && !sniperHandlerActive();
}

bool CityPlayback::beginPlayerCarEntry(const CityOpening& opening, size_t side)
{
    if (!vehicle || !opening.vehicleActor) throw std::logic_error("OG-602: the player's car entry without the CityPlayback car.");
    auto& car = *vehicle;
    // OG-465 review: the walk's end, PlayerTest::onTargetReached 0x3017b0, clears combatMode (+0x164 = 0 at
    // 0x3017b8) before the door clips, as RetailPlayer::onTargetReached does: the 5000 ms combat exit's
    // goFromCombatToIdle does not wait for the exit.
    attackControl.combatMode = false;
    car.occupied = true;
    enteredVehicle = true;
    car.entrySide = side;
    car.seatedMs = 0;
    if (!doorClip(opening.actors[*opening.vehicleActor], side, "car_open_door")) return false;
    // OG-546: a door that already stands open (an NPC left it so): PlayerTest::updateCarInteraction case 1 goes on to
    // +372 3 without Vehicle::openDoor, so the player's sequence starts behind his open clip and no sound plays. Its
    // isDoorOpened 0x307e59 reads +1002 / +1003 alone: a door still closing (+1004 / +1005) counts as open too.
    const bool open = opening.vehicleCharacterClips && car.physics && car.physics->hasDoorAnimators() &&
                      car.physics->vehicle().isDoorOpened(side == 0);
    beginDoorAction(side, false, open);
    if (open) holdDoorOpen(opening);
    return !open;
}

void CityPlayback::playerRunReplacesClip() { cityPlayerRunReplacesClip(*this); }

void CityPlayback::playerMoveToRunAnimation(const CityOpening& opening, bool run, bool loop, bool rootMotion,
                                            bool directional, float speed)
{
    if (!run && !playerMoveToRun) return;
    // The clock CityRender advances on the player is updatePlayerAnimation's (PlayerTest::Update's updateAnim), which runs
    // with the opening's player Character (CityOpening::payphone); without it the run would never move or end.
    if (!player || !opening.payphone)
        throw std::logic_error("OG-614: PlayerTest::moveTo's setAnim(188) without the player's Character clock "
                               "(pose / CityOpening::payphone).");
    const auto& actor = openingPlayer(opening);
    const auto id = cityPlayerSpecificAnimation(*this, actor, 188);
    auto& clock = playerCombat.clock;
    if (run) {
        MeleeBody self{&playerCombat, &*player, &playerHealth, &actor, nullptr, "Player", true};
        // Character::setAnimation 0x2f1d91: the same animation returns at 0x2f1dc0; an unfinished clip it may not
        // interrupt keeps the clock (CityPlayback's selectRetailAnimation, as for every other clip on it).
        // OG-622: moveTo's is PlayerTest::setAnim 0x3018d1 (0x3024a2), so it takes the root's X / Y as the cache.
        if (playerMoveOnClock) cityPlayerSetAnim(self, id, loop, rootMotion, directional, speed);
        else meleeSetAnimation(self, id, speed, loop, rootMotion, directional);
        playerMoveToRun = clock.animation == id;
        if (playerMoveToRun) player->walking = false; // the clock's clip is drawn (cityPlayerCombatClip)
        return;
    }
    playerMoveToRun = false;
    if (clock.animation != id) return;
    playerCombat.lastAnimation = clock.animation;
    guardRetailAnimationSelection(clock, {-1, 1.f, false, false, false}, playerCombat.movementFlags, false);
}

bool CityPlayback::orientPlayerTowards(const std::array<float, 3>& direction, float unknown336)
{
    if (!player) throw std::logic_error("OG-602: PlayerTest::orientTowards 0x302241 without the player pose.");
    // GetRight (vt+0x38) and GetFront (vt+0x3c) of the root scene node whose rotation is the pose yaw (meleeRotation).
    const auto rotation = meleeRotation(player->yaw);
    const auto turn = retailPlayerOrientTurn(meleeRight(rotation), retailSceneNormalizeVector(direction), unknown336);
    // sceneNode vt+0xa8 getRotation, quaternion().set(0, 0, angle) 0x2185c9, operator* 0x24eb35, vt+0xac setRotation.
    const auto turned = retailActorQuaternionMultiply(rotation, retailSceneYawQuaternion(turn.angle));
    player->yaw = meleeYaw(turned);
    // 0x3022f8..0x302310: facing (Character +0x38) = GetFront().
    const auto front = meleeFront(meleeRotation(player->yaw));
    playerFacing = {front[0], front[1], front[2]};
    return turn.aligned;
}

void CityPlayback::runPlayerMoveTo(const CityOpening& opening, const CityTerrain& terrain, double deltaMs, bool run)
{
    const bool wasRunning = std::exchange(playerMoveToRun, run);
    if (!run && !wasRunning) return;
    if (!player) throw std::logic_error("OG-602: PlayerTest::moveTo's run without the player pose.");
    auto& pose = *player;
    const auto elapsed = std::clamp(deltaMs, 0., 50.);
    const auto front = meleeFront(meleeRotation(pose.yaw));
    const auto planar = std::hypot(front[0], front[1]);
    const auto distance = float(elapsed * 0.001) * cityPlayerRunSpeed(*this, opening);
    // The run's last frame (another animation replaced 188) only ends the pose's run clip, as walk() does at a stop.
    const bool moving = run && planar > 0.001f &&
        cityPlayerRunStep(terrain, pose, cityPlayerWalkBody(*this), float(front[0] / planar), float(front[1] / planar),
                          distance, elapsed);
    pose.clipTimeMs = (pose.walking == moving ? pose.clipTimeMs : 0) + elapsed;
    pose.walking = moving;
}

void CityPlayback::raiseNpcVehicleEvent(const CityOpening& opening, const CityTerrain& terrain, int32_t id,
                                        RetailLevelObject* car)
{
    AiScope scope(*this, opening, terrain);
    scope.manager().raise(RetailAiEvent(19, id, car)); // EvNPCVehicle {19, +8 = id, +12 = car}
}

bool CityVehiclePose::ownsDoors() const { return spawnPointCar && physics && physics->hasDoorAnimators(); }

void CityPlayback::beginDoorAction(size_t side, bool exiting, bool alreadyOpen)
{
    // OG-546: a SpawnPoint car's doors are its Vehicle's: openDoor 0x313a7d of the entry, openDoorFromInside 0x3139f9 of the
    // exit. The caller plays sound 122 (CityDoorSounds::opening); the player's clips alone run on doorAction.
    if (vehicle->ownsDoors() && !alreadyOpen) {
        auto& car = vehicle->physics->vehicle();
        if (exiting) car.openDoorFromInside(side == 0);
        else car.openDoor(side == 0);
    }
    vehicle->doorAction = CityVehiclePose::DoorAction{side, exiting, 0, vehicle->ownsDoors() || alreadyOpen};
    vehicle->driverThrow.reset();
    controlLock(); // Character::openVehicleDoor 0x2f508c / 0x2f50be, updateCarInteraction 0x3041a2, stopDriving 0x3047c6
}

void CityPlayback::closePlayerCarDoor(bool left)
{
    if (!vehicle || !vehicle->physics || !vehicle->physics->hasDoorAnimators()) return;
    auto& car = vehicle->physics->vehicle();
    if (vehicle->ownsDoors() || car.isDoorOpened(left)) car.closeDoor(left);
}

std::array<bool, 2> CityPlayback::playerCarDoorsClosed() const
{
    if (!vehicle || !vehicle->physics || !vehicle->physics->hasDoorAnimators())
        throw std::logic_error("OG-546: the door words of a car without door animators.");
    const auto& car = vehicle->physics->vehicle();
    return {car.isDoorClosed(true), car.isDoorClosed(false)};
}

void CityPlayback::endDoorAction(bool keepLock)
{
    const auto& door = *vehicle->doorAction;
    vehicle->seatedYaw = door.exiting ? std::nullopt : std::optional<float>(vehicle->yaw + (door.side == 0 ? -90.f : 90.f));
    vehicle->doorAction.reset();
    vehicle->driverThrow.reset();
    if (!keepLock) controlUnlock(); // PlayerTest::updateCarInteraction 0x304288, PlayerTest::finishedStopDriving 0x301e9a
}

void CityPlayback::beginDriverThrow(const CityOpening& opening, int32_t id)
{
    if (!vehicle || !vehicle->doorAction || vehicle->doorAction->exiting)
        throw std::logic_error("OG-686: PlayerTest::updateCarInteraction case 12 without the car's open door.");
    const auto& clips = openingPlayer(opening).combatClips;
    const auto clip = clips.find(id);
    if (clip == clips.end())
        throw std::logic_error("OG-686: the player has no anim_ingame clip " + std::to_string(id) + ".");
    holdDoorOpen(opening);
    vehicle->driverThrow = CityVehiclePose::DriverThrow{id, 0., double(clip->second.durationMs)};
}

void CityPlayback::holdDoorOpen(const CityOpening& opening)
{
    if (!vehicle || !vehicle->doorAction || !opening.vehicleCharacterClips)
        throw std::logic_error("OG-686: PlayerTest +372 12 / 3 without the car's open door.");
    vehicle->doorAction->elapsedMs = (*opening.vehicleCharacterClips)[vehicle->doorAction->side].open.durationMs;
}

bool CityPlayback::beginJumpOutDoor(const CityOpening& opening, size_t side, float rate)
{
    if (!vehicle || !opening.vehicleActor) return false;
    // Vehicle::openDoorFromInside 0x3139f9: the door flag (+0x3ea left / +0x3eb right) = 0 and setDoorAnim("car_exit_car")
    // restart the door's timeline at its clip start. OG-546: on a SpawnPoint car the Vehicle's own.
    if (vehicle->ownsDoors()) {
        vehicle->physics->vehicle().openDoorFromInside(side == 0);
        return true;
    }
    vehicle->jumpOutDoor = CityVehiclePose::InsideDoor{side, 0., rate};
    return true;
}

void CityPlayback::placeJumpOutPlayer(const CityTerrain& terrain, const std::array<float, 3>& door, float yaw)
{
    if (!player || !vehicle) throw std::logic_error("OG-608: the jump-out's Character::SetPosition without the player or car.");
    auto& pose = *player;
    auto& car = *vehicle;
    pose.position = door;
    if (const auto hit = terrain.groundContact(door, pose.groundTriangle)) {
        pose.position[2] = hit->height;
        pose.groundTriangle = hit->triangle;
    }
    pose.yaw = yaw;
    pose.walking = false;
    pose.clipTimeMs = 0;
    // Character::SetPosition 0x2f2c61 places the collision body too (CityCharacterBody::place).
    if (characterBodies && characterBodies->player && characterBodies->player->body)
        characterBodies->player->body->place(pose.position);
    // Vehicle::stopDriving 0x309188 (stopDriving 0x3047ba): the driver leaves; the drive input stops. The exit's own
    // seat leaving (drive()'s exit block) also sets the gear and lights; no Vehicle::immobilize here: the car coasts.
    car.occupied = false;
    car.gear = 1;
    car.updateLights(false);
    car.buttonExitSide.reset();
    scriptedVehicleExit = false;
    ++jumpOutPlacements;
}

void CityPlayback::placeThrownOutPlayer(const CityTerrain& terrain, const std::array<float, 3>& seat, float yaw)
{
    placeJumpOutPlayer(terrain, seat, yaw); // the same leaving of CityRender's seat, at the seat point
    --jumpOutPlacements;
    vehicle->speed = 0; // Vehicle::Stop at 0x2f4d48
    vehicle->driverShown = false;
    playerThrownOut = true;
}

bool CityPlayback::syncPlayerBodyToPosition()
{
    auto* bodies = characterBodies.get();
    auto* body = bodies && bodies->player ? bodies->player->body.get() : nullptr;
    if (!body || !player) return false;
    auto* b2 = body->collisionBody();
    if (!b2) return false;
    // 0x3044c4..0x3044f6: GetPosition().X / 100, GetPosition().Y / 100 (two GetPosition calls), angle 0.0f.
    b2->SetXForm(b2Vec2(player->position[0] / 100.f, player->position[1] / 100.f), 0.0f);
    return true;
}

void CityPlayback::facePlayerAwayFromVehicleRight(const std::array<float, 3>& right)
{
    playerFacing = {-right[0], -right[1], -right[2]};
}

float cityPlayerSceneYaw(const std::array<float, 4>& rotation) { return meleeYaw(rotation); }

bool CityPlayback::playerJumpOutAnimation(const CityOpening& opening, const CityTerrain& terrain, int32_t id, float speed,
                                          bool loop, bool rootMotion, bool directional)
{
    (void)terrain;
    auto& clock = playerCombat.clock;
    // OG-595: and the thrown-out clips 30..33 (case 14's 0x304c0e).
    if (!cityPlayerLeavesCarOnClock(id) && !(id == -1 && cityPlayerLeavesCarOnClock(clock.animation))) return false;
    if (id != -1) playerThrownOut = false; // the clip on the clock keeps the collisions removed from here on
    // The clock CityRender advances on the player is updatePlayerFight's (PlayerTest::Update's updateAnim), which runs
    // with the opening's player Character (CityOpening::payphone); without it the clip would never end.
    if (!player || !opening.payphone)
        throw std::logic_error("OG-608: Character::setAnimation " + std::to_string(id) +
                               " of the jump-out without the player's Character clock (pose / CityOpening::payphone).");
    MeleeBody self{&playerCombat, &*player, &playerHealth, &openingPlayer(opening), nullptr, "Player", true};
    meleeSetAnimation(self, id, speed, loop, rootMotion, directional);
    return true;
}

void CityPlayback::controlLock()
{
    controlLockWord = true;
}

void CityPlayback::controlUnlock()
{
    // OG-504: `[r0] == [r0 + 4]`: not with the SniperControlHandler active either (FPSCamera::enter's unlock).
    if (!(vehicle && vehicle->occupied) && !sniperHandlerActive()) attackControl.stickEnabled = true;
    controlLockWord = false;
}

void CityPlayback::failureScreenDestroyed(const CityOpening& opening, const CityTerrain& terrain, bool holdsVehicleWord,
                                          bool payphoneTargetLocked)
{
    controlUnlock();                                                                // CControlManager::unlock 0x2e1fc2
    playerTestStop(opening, terrain, holdsVehicleWord, payphoneTargetLocked); // vt+0xc PlayerTest::Stop 0x2e1fce
}

void CityPlayback::failureScreenDestroyed(bool holdsVehicleWord)
{
    controlUnlock();                  // CControlManager::unlock 0x2e1fc2
    playerTestStop(holdsVehicleWord); // vt+0xc PlayerTest::Stop 0x2e1fce
}

void CityPlayback::playerTestStop(const CityOpening& opening, const CityTerrain& terrain, bool holdsVehicleWord,
                                  bool payphoneTargetLocked)
{
    playerCharacterStop(opening);                                  // Character::Stop 0x301a42
    if (holdsVehicleWord && vehicle) vehicle->speed = 0;              // Vehicle::Stop 0x301a52
    clearPlayerTarget(opening, terrain, payphoneTargetLocked); // _SetTarget(NULL, false) 0x301a68
}

void CityPlayback::playerTestStop(bool holdsVehicleWord)
{
    if (playerMoveOnClock)
        throw std::logic_error("OG-622: PlayerTest::Stop 0x301a3d without the CityRender scene: Character::Stop's "
                               "setAnimation(212) needs the opening's Player.");
    if (player) player->walking = false;              // Character::Stop 0x301a42
    if (holdsVehicleWord && vehicle) vehicle->speed = 0; // Vehicle::Stop 0x301a52
    // _SetTarget(NULL, false) 0x301a68 with no CityRender scene: NPC::notifyTargeted(false) of a fight Character lock
    // needs the opening and terrain (its EvNPC goes through the fight NPCs' AIManager), so that case refuses.
    if (!cityOg564NoReleaseNotify() && playerLockMelee(false))
        throw std::logic_error("OG-605: PlayerTest::Stop 0x301a3d's _SetTarget(NULL, false) of a fight Character lock "
                               "without the CityRender scene (NPC::notifyTargeted(false) 0x2fedad needs it).");
    locoLockTarget.reset();
}

CityMeleeState* CityPlayback::playerLockMelee(bool payphoneTargetLocked, bool* payphoneLockWithoutCharacter)
{
    if (payphoneLockWithoutCharacter) *payphoneLockWithoutCharacter = false;
    // A fight Character is +0x108 while it is the lock (updatePlayerLock: a name that is no fight Character is no lock).
    if (locoLockTarget) {
        const auto found = locoOpponents.find(*locoLockTarget);
        return found != locoOpponents.end() ? &found->second.melee : nullptr;
    }
    if (!payphoneTargetLocked) return nullptr;
    // The payphone lock: from ActorAttack (29) the attacker is a Character (payphonePursuer / payphoneAttack); before it
    // the lock names WaitForLock's placement, for which CityRender has no Character.
    if (payphonePursuer && payphoneAttack) return &payphoneMelee;
    if (payphoneLockWithoutCharacter) *payphoneLockWithoutCharacter = true;
    return nullptr;
}

void CityPlayback::notifyPlayerTargetReleased(const CityOpening& opening, const CityTerrain& terrain,
                                              bool payphoneTargetLocked)
{
    if (cityOg564NoReleaseNotify()) return;
    bool withoutCharacter = false;
    auto* melee = playerLockMelee(payphoneTargetLocked, &withoutCharacter);
    if (withoutCharacter) ++playerTargetReleaseWithoutCharacter;
    // 0x30127a / 0x30128c: NULL, or s_type[+0x24] != 5, goes straight to the store. Both CityRender locks are NPCs (5).
    if (!melee) return;
    // NPC::notifyTargeted 0x2fedad: Application +0x50 WeaponManager::getCurrentWeapon (0x2fedc8; a NULL manager is the
    // original's NULL `this`), its result unused on the false branch.
    auto* manager = playerArmory ? playerArmory->weaponManager() : nullptr;
    if (!manager)
        throw std::logic_error("OG-605: NPC::notifyTargeted 0x2fedad before GS3DStuff::load step 9 (Application +0x50 "
                               "WeaponManager is NULL: original NULL dereference).");
    static_cast<void>(manager->getCurrentWeapon());
    if (!player || !opening.payphone)
        throw std::logic_error("OG-605: NPC::notifyTargeted(false) of the player's lock without the Player.");
    // EvNPC {16, 4, npc} through EventManager::raise 0x35494d (the fight NPCs' AIManager: MeleeNpc::raiseNpcEvent); the
    // `character` argument (this + 4) is stored only on the true branch (+312, 0x2fee08).
    MeleeNpc self(*this, opening, terrain,
                  MeleeBody{&playerCombat, &*player, &playerHealth, &openingPlayer(opening), nullptr, "Player", true});
    self.raiseNpcEvent(4, meleeToken(*melee));
    ++playerTargetReleaseNotifications;
}

void CityPlayback::clearPlayerTarget(const CityOpening& opening, const CityTerrain& terrain, bool payphoneTargetLocked)
{
    // _SetTarget 0x301261: the old target's notify (0x301302..0x301308) before the +0x108 store (0x301292).
    notifyPlayerTargetReleased(opening, terrain, payphoneTargetLocked);
    locoLockTarget.reset();
}

bool cityRewindKeepsPlayerCar(const std::optional<CityVehiclePose>& car, const RetailPlayer* player,
                              RetailPlayerHost* host, bool getVehicleIsCar)
{
    if (!car || car->health <= 0) return false; // Vehicle::isDead 0x307b71 (vt+0x54, 0x339be2)
    if (!player) return car->occupied;
    if (!host) throw std::logic_error("OG-632: Script::rewind's keep test without the native PlayerTest's host.");
    return getVehicleIsCar &&                                       // vt+0x1c (0x339c04)
           (player->flags240 & RetailPlayer::inVehicleFlag) &&      // flags240 & 0x400 (0x339c1a)
           static_cast<bool>(player->getVehicle(*host));            // vt+0xbc 0x339c26: thunk 0x30121c -> 0x301231
}

bool cityFailureCameraSeated(const std::optional<CityVehiclePose>& car, const RetailPlayer* player,
                             RetailPlayerHost* host)
{
    if (!player) return car && car->occupied;
    if (!host) throw std::logic_error("OG-632: GSFailure's camera test without the native PlayerTest's host.");
    return (player->flags240 & RetailPlayer::inVehicleFlag) && // 0x2e21ce
           static_cast<bool>(player->getVehicle(*host));        // vt+0xbc 0x2e21dc: thunk 0x30121c -> 0x301231
}

bool cityCheckVehicleProximityRuns(const RetailPlayer& player, RetailPlayerHost& host)
{
    // 0x2e0a1a..0x2e0a20: flags240 & 0x400 set branches to 0x2e0b90, whose getVehicle (0x2e0b98) non-NULL skips the call
    // (0x2e0b9e -> 0x2e0a36) and NULL returns to 0x2e0a24.
    if ((player.flags240 & RetailPlayer::inVehicleFlag) && player.getVehicle(host)) return false;
    return player.carState == RetailPlayerCarState::none; // 0x2e0a2a..0x2e0a34: +372 == 0 reaches 0x2e0bfa
}

void CityPlayback::syncScriptControlLock(bool inCinematic, bool fadeRunning)
{
    if (inCinematic && !scriptLockCinematic) controlLock();   // ScriptManager::setState 0x33f288
    if (!inCinematic && scriptLockCinematic) controlUnlock(); // ScriptManager::setState 0x33f42a
    if (fadeRunning)
        controlLock();                                        // FadeOut 0x33ae90 / 0x33c9ac, FadeIn 0x33aeea / 0x33c9f2
    else if (scriptLockFade && !inCinematic)
        controlUnlock();                                      // the fade's end: 0x33cb54 / 0x33cb9c
    scriptLockCinematic = inCinematic;
    scriptLockFade = fadeRunning;
}

std::pair<const CityAnimationClip*, double> cityPlayerCombatClip(const CityActor& actor, const CityPlayback& playback)
{
    // On the player's clock -1 also stands for PlayerTest's idle 165; only a dead player's -1 after a death clip (OG-565:
    // 175 / 86, which switchCombatAnimation cleared with +240 0x2000 -> 0x4000) is the original's -1, whose animator holds
    // the clip's last frame until PlayerTest::Respawn (flags240 = 0, health).
    const auto& melee = playback.playerCombat;
    if (melee.clock.animation == -1 &&
        !((melee.movementFlags & 0x4000u) && playback.playerHealth <= 0 &&
          (melee.lastAnimation == 175 || melee.lastAnimation == 86)))
        return {nullptr, 0};
    return cityMeleeClip(actor, playback.playerCombat);
}

bool CityPlayback::playerPunching() const
{
    switch (playerCombat.clock.animation) {
    case 90: case 91: case 92: case 93: case 94: case 95: case 144: return true;
    default: return false;
    }
}

void CityPlayback::playerGoToCombatIdle(const CityOpening& opening, const CityTerrain& terrain)
{
    if (!player || !opening.payphone) return;
    MeleeNpc self(*this, opening, terrain,
                  MeleeBody{&playerCombat, &*player, &playerHealth, &openingPlayer(opening), nullptr, "Player", true});
    retailCharacterGoToCombatIdle(self.context().characterContext()); // Fists: +240 |= 0x04000000, 89 looped
}

namespace {
// The player's Character as Character::goFromCombatToIdle 0x2f27c9 and (OG-497) Character::switchWeapon 0x2f28ed reach
// it: +124 (165 for the clock's -1), +236, setAnimation (the player's 165 is its clock's -1, combatSetAnimation),
// getSpecificAnimation (context 0), goToIdle. OG-497: vt+0xd8 getWeapon is PlayerTest::getWeapon 0x301745
// (WeaponManager::getCurrentWeapon's Weapon: read from 0x40, a projectile / sniper gun clip) and Character::ready
// 0x2f26ad (+240 bit 22, which Character::switchWeapon sets) the ported retailCharacterReady over the same Character.
class CityPlayerCharacter final : public RetailCharacterWeaponSwitch {
public:
    CityPlayerCharacter(CityPlayback& playback, MeleeNpc& npc) : playback(playback), npc(npc) {}
    std::int32_t currentAnimation() override { return npc.combatAnimation(); }
    std::uint32_t& flags240() override { return npc.combatFlags240(); }
    void setAnimation(std::int32_t id, float speed, bool loop, bool rootMotion, bool directional) override
    {
        npc.combatSetAnimation(id, speed, loop, rootMotion, directional);
    }
    std::int32_t specificAnimation(std::int32_t request) override { return npc.combatSpecificAnimation(request); }
    RetailWeapon* weapon() override
    {
        auto* manager = playback.playerArmory ? playback.playerArmory->weaponManager() : nullptr;
        auto* current = manager ? manager->getCurrentWeapon() : nullptr;
        if (!current) meleeUnported("PlayerTest::getWeapon 0x301745 with no Player WeaponManager (Application +0x50)");
        return &current->weapon();
    }
    void ready(float speed) override { retailCharacterReady(npc.context().characterContext(), speed); }
    void goToIdle() override { npc.combatGoToIdle(); }

private:
    CityPlayback& playback;
    MeleeNpc& npc;
};
} // namespace

void CityPlayback::playerGoFromCombatToIdle(const CityOpening& opening, const CityTerrain& terrain)
{
    if (!player || !opening.payphone) return;
    MeleeNpc self(*this, opening, terrain,
                  MeleeBody{&playerCombat, &*player, &playerHealth, &openingPlayer(opening), nullptr, "Player", true});
    CityPlayerCharacter character(*this, self);
    retailCharacterGoFromCombatToIdle(character);
}

bool CityPlayback::playerSwitchWeapon(const CityOpening& opening, const CityTerrain& terrain, bool switchLocked,
                                      bool unarmed)
{
    if (!player || !opening.payphone)
        throw std::logic_error("OG-497: PlayerTest::switchWeapon 0x3016b5 without the Player (PlayerTest::GetPlayer).");
    auto* manager = playerArmory ? playerArmory->weaponManager() : nullptr;
    if (!manager)
        throw std::logic_error("OG-497: PlayerTest::switchWeapon 0x3016b5 before GS3DStuff::load step 9 (Application "
                               "+0x50 WeaponManager is NULL: original NULL dereference).");
    MeleeNpc self(*this, opening, terrain,
                  MeleeBody{&playerCombat, &*player, &playerHealth, &openingPlayer(opening), nullptr, "Player", true});
    // PlayerTest's calls (retail_weapon_manager.h RetailPlayerWeaponHost). The target is the Player's Character +260
    // (PlayerTest +0x108) as a token: a fight Character's CityMeleeState, passed back to category / notifyTargeted only.
    struct CityPlayerWeaponSwitchHost final : RetailPlayerWeaponHost {
        CityPlayback& playback;
        MeleeNpc& self;
        CityPlayerArmory& armory;
        CityPlayerWeaponSwitchHost(CityPlayback& p, MeleeNpc& s, CityPlayerArmory& a) : playback(p), self(s), armory(a) {}
        void hudSwitchWeapon() override { armory.hudSwitchWeapon(); }              // 0x3238ad
        void hudSwitchWeapon(std::int32_t id) override { armory.hudSwitchWeapon(id); } // 0x323d19
        void characterSwitchWeapon() override // Character::switchWeapon 0x2f28ed (this + 4)
        {
            CityPlayerCharacter character(playback, self);
            retailCharacterSwitchWeapon(character);
        }
        CityMeleeState* targetMelee()
        {
            const auto& name = playback.playerCombat.target;
            if (!name) return nullptr;
            // A fight Character is PlayerTest +0x108 while it is the lock (locoLockTarget): PlayerTest::Update's lock
            // block lets a dead or hidden one go (_SetTarget(0, ...) clears +0x108).
            if (const auto found = playback.locoOpponents.find(*name); found != playback.locoOpponents.end())
                return playback.locoLockTarget == *name ? &found->second.melee : nullptr;
            if (playback.payphonePursuer && playback.payphoneAttack && playback.payphoneAttack->attacker == *name)
                return &playback.payphoneMelee;
            return nullptr; // a Character no longer in the world: no object to read
        }
        RetailLevelObject* target() override // PlayerTest +0x108
        {
            auto* melee = targetMelee();
            return melee ? reinterpret_cast<RetailLevelObject*>(meleeToken(*melee)) : nullptr;
        }
        std::int32_t category(RetailLevelObject* object) override // LevelObject::s_type[+36]
        {
            auto* melee = targetMelee();
            if (!melee || object != reinterpret_cast<RetailLevelObject*>(meleeToken(*melee)))
                throw std::logic_error("OG-497: LevelObject::s_type of an object that is not the Player's target.");
            return 5; // a fight Character is an NPC (s_type 5)
        }
        void notifyTargeted(RetailLevelObject* object) override // NPC::notifyTargeted(true, Player) 0x2fedad
        {
            auto* melee = targetMelee();
            if (!melee || object != reinterpret_cast<RetailLevelObject*>(meleeToken(*melee)))
                throw std::logic_error("OG-497: NPC::notifyTargeted of an object that is not the Player's target.");
            auto* weapon = armory.weaponManager()->getCurrentWeapon(); // 0x2fedc8, read first
            if (!weapon) throw std::logic_error("NPC::notifyTargeted(true) dereferences a NULL current weapon.");
            melee->targetedByPlayer = true; // NPC +312 = character (0x2fee08)
            ++playback.playerTargetNotifications;
            self.raiseNpcEvent(weapon->isGun() || weapon->isProjectile() ? 3 : 4, meleeToken(*melee));
        }
    } host(*this, self, *playerArmory);
    RetailPlayerWeaponState state;
    state.weaponSwitchLocked = switchLocked; // PlayerTest +0x1f8
    if (switchLocked) return false;          // 0x3016c8: return
    retailPlayerSwitchWeapon(state, host, *manager, unarmed);
    ++playerWeaponSwitches;
    return true;
}

bool CityPlayback::playerGoToIdle(const CityOpening& opening, const CityTerrain& terrain)
{
    if (!player || !opening.payphone) return false;
    MeleeNpc self(*this, opening, terrain,
                  MeleeBody{&playerCombat, &*player, &playerHealth, &openingPlayer(opening), nullptr, "Player", true});
    // isCurrentAnimation 0x2f1d0c reads +124, which the player's clock shows as -1 for PlayerTest's idle 165
    // (combatAnimation); combatGoToIdle then selects it.
    if (self.combatAnimation() != self.combatSpecificAnimation(165)) self.combatGoToIdle();
    return true;
}

void CityPlayback::playerStartTurn(const CityOpening& opening, const CityTerrain& terrain, float speed)
{
    if (!player) throw std::logic_error("OG-646: Character::startTurn 0x2f1781 without the player pose.");
    const auto& d = playerTurn.direction;
    if (!((d[0] * d[0] + d[1] * d[1]) + d[2] * d[2] > 0.f)) return; // 0x2f17ca
    playerTurn.speed = speed;
    playerTurn.turning = true;
    MeleeNpc self(*this, opening, terrain,
                  MeleeBody{&playerCombat, &*player, &playerHealth, &openingPlayer(opening), nullptr, "Player", true});
    self.combatSetAnimation(201, 1.f, true, false, false); // 0x2f17f0: the literal 0xc9, no getSpecificAnimation
}

void CityPlayback::updatePlayerTurn(const CityOpening& opening, const CityTerrain& terrain)
{
    if (!playerTurn.turning) return; // 0x304eec
    if (!player) throw std::logic_error("OG-646: Character::turnToward 0x2f22d5 without the player pose.");
    MeleeNpc self(*this, opening, terrain,
                  MeleeBody{&playerCombat, &*player, &playerHealth, &openingPlayer(opening), nullptr, "Player", true});
    // GetRight and GetFront read the scene node's cached absolute transformation, which setRotation does not refresh: the
    // test after the turn uses the front from before it.
    struct Heading final : RetailActorHeadingHost {
        MeleeNpc& n;
        const RetailActorHeadingPoint right, front;
        explicit Heading(MeleeNpc& npc) : n(npc), right(npc.combatRight()), front(npc.combatFront()) {}
        RetailActorHeadingPoint getPosition() override { return n.combatPosition(); }
        RetailActorHeadingPoint getRight() override { return right; }
        RetailActorHeadingPoint getFront() override { return front; }
        RetailActorHeadingQuaternion getRotation() override { return n.combatRotation(); }
        void setRotation(const RetailActorHeadingQuaternion& q) override { n.combatSetRotation(q); }
    } heading{self};
    if (!retailActorTurnTowardDirection(heading, playerTurn.direction, playerTurn.speed)) return;
    self.combatSetAnimation(self.combatSpecificAnimation(165), 1.f, false, false, false); // 0x305460..0x30547c
    playerTurn.turning = false;
    playerTurn.direction = {}; // 0x305484..0x30548c; +0x11c keeps the speed
}

std::optional<std::array<float, 3>> CityPlayback::scriptObjectPosition(const CityOpening& opening,
                                                                       std::string_view name) const
{
    if (name == "Player") return player ? std::optional(player->position) : std::nullopt;
    if (const auto* car = namedCar(opening, name)) return car->position; // OG-579: left cars too
    if (const auto opponent = locoOpponents.find(name); opponent != locoOpponents.end())
        return opponent->second.pose.position;
    return std::nullopt;
}

void CityPlayback::bindPlayerScriptMove(RetailTravelHooks& travel, const CityOpening& opening, const CityTerrain& terrain,
                                        const RetailScriptTransformations& transformations,
                                        std::function<void(const CityCinematicPlacement&)> teleport)
{
    travel.objectFront = [&transformations](std::string_view name) -> std::optional<std::array<float, 3>> {
        const auto found = transformations.find(name);
        if (found == transformations.end()) return std::nullopt;
        // Transformation::GetFront 0x30794d: its own rotation applied to (0, -1, 0), which is the GetFront 0x31782d of a
        // Character that teleportTo gives this rotation (quaternion::operator* 0x251d99 and getMatrix_transposed 0x1c7f4d
        // turn the same way). So it is the front of the pose the city's teleport leaves here (teleportedYaw).
        return meleeFront(meleeRotation(teleportedYaw(cityTeleportTarget(found->second).rotation)));
    };
    travel.playerSetTurnDirection = [this](const std::array<float, 3>& direction) { playerSetTurnDirection(direction); };
    travel.playerStartTurn = [this, &opening, &terrain](float speed) { playerStartTurn(opening, terrain, speed); };
    travel.movePlayer = [&transformations, teleport = std::move(teleport)](std::string_view name) {
        const auto found = transformations.find(name);
        if (found == transformations.end())
            throw RetailScriptError("unbound host: ScriptManager::moveObject 0x0033f0f9 (the Player to " +
                                    std::string(name) + ", which is not a Transformation)");
        teleport(found->second);
    };
}

void CityPlayback::playerSetNextAnimation(int32_t id)
{
    if (!(playerCombat.movementFlags & 0x800u)) playerCombat.clock.nextAnimation = id;
}

uint32_t cityScriptCharacterFlags4(uint32_t recordFlags4, bool released)
{
    return ((recordFlags4 & ~0x410u) | 3u) | (released ? 0x400u : 0u);
}

bool cityScriptCharacterForceDespawned(uint32_t recordFlags4, bool released)
{
    return (cityScriptCharacterFlags4(recordFlags4, released) & 0x490u) != 0; // 0x2dc3c0: tst +4, #0x490
}

namespace {
// OG-418: one fight NPC as GS3DStuff::checkForDespawn 0x2dd0c1 reads it. The walk reads it only through
// CityFightNpcDespawnWorld; no production GameObjectManager stands behind its list calls.
class CityFightNpcObject final : public RetailGameObjectListEntity {
public:
    explicit CityFightNpcObject(std::string name) : actorName(std::move(name)) {}
    void update(int32_t) override { unreached("LevelObject::update"); }
    const char* name() const override { return actorName.c_str(); }
    int32_t levelCategory() override { return 5; }
    bool isDead() override { unreached("LevelObject vt+0x54 (read through CityFightNpcDespawnWorld)"); }
    int32_t metatype() override { unreached("LevelObject::GetMetatype 0x316a51"); }
    void setName(std::string_view) override { unreached("LevelObject::setName"); }

private:
    std::string actorName;
    [[noreturn]] void unreached(const char* callee) const
    {
        throw std::logic_error(std::string("OG-418: ") + callee + " of the fight NPC " + actorName +
                               " outside GS3DStuff::checkForDespawn.");
    }
};

// The words checkForDespawn reads of a fight NPC and of the player, over CityPlayback's owners.
struct CityFightNpcDespawnView {
    uint32_t flags4 = 0;                   // LevelObject +4 (cityScriptCharacterFlags4)
    bool dead = false;                     // vt+0x54 Character::isDead: health <= 0
    const std::array<float, 3>* position;  // vt+0x30 GetPosition (NULL: CityPlayback holds no pose for it)
    int32_t state428 = 0;                  // NPC +428 (NPC::Load's record unknown72[0])
    uint32_t flags356 = 0;                 // NPC +356
    std::array<float, 3> player{};         // (PlayerTest + 4) vt+0x30: the seated player follows his car
    std::array<float, 3> outerCenterCiv{}; // SpawnPoint::s_outterCenterCiv of this frame's UpdateSpawnCenters
};

class CityFightNpcDespawnWorld final : public RetailGs3dWorld {
public:
    CityFightNpcDespawnWorld(const CityFightNpcDespawnView& npc, CityFightNpcObject& self) : view(npc), object(self) {}
    bool despawned = false;
    bool positionMissing = false;

    std::uint32_t flags4(RetailGs3dObject o) override { return need(o, "LevelObject +4").flags4; }
    std::int32_t category(RetailGs3dObject o) override { need(o, "LevelObject::s_type"); return 5; }
    bool isDead(RetailGs3dObject o) override { return need(o, "Character vt+0x54 isDead").dead; }
    RetailGs3dPoint position(RetailGs3dObject o) override
    {
        const auto* p = need(o, "LevelObject vt+0x30 GetPosition").position;
        if (!p) {
            // Not reached by a retail script (the payphone attacker is placed before its ActorAttack); the caller
            // counts it and keeps the NPC.
            positionMissing = true;
            return {0.f, 0.f, 0.f};
        }
        return *p;
    }
    std::int32_t npcState428(RetailGs3dObject o) override { return need(o, "NPC +428").state428; }
    std::uint32_t npcFlags356(RetailGs3dObject o) override { return need(o, "NPC +356").flags356; }
    std::int32_t vehicleKind240(RetailGs3dObject) override { notCar("Vehicle +240"); }
    std::uint32_t vehicleFlags344(RetailGs3dObject) override { notCar("Vehicle +344"); }
    std::int32_t vehicleRadius928(RetailGs3dObject) override { proximityOnly("Vehicle +928"); }
    bool getPlayer() override { return true; } // the walk runs only with CityPlayback::player
    RetailGs3dPoint playerPosition() override { return view.player; }
    bool playerFieldIs(PlayerField, RetailGs3dObject) override { notCar("PlayerTest +368 / +312 / +316"); }
    void setPlayerNearVehicle(RetailGs3dObject) override { proximityOnly("PlayerTest +312 store"); }
    RetailGs3dObject playerMoveToTarget() override { proximityOnly("PlayerTest +368"); }
    std::uint32_t playerFlags240() override { proximityOnly("PlayerTest +240"); }
    bool playerHasVehicle() override { proximityOnly("Character::getVehicle"); }
    RetailGs3dPoint playerVehiclePosition() override { proximityOnly("PlayerTest::getVehicle 0x301231"); }
    RetailGs3dPoint outerCenterCivilian() override { return view.outerCenterCiv; }
    RetailGs3dPoint outerCenterCar() override { notCar("SpawnPoint::s_outterCenterCar"); }
    RetailGs3dObject despawn(RetailGs3dObject o) override
    {
        // GameObjectManager::despawn 0x316579: a named object is LevelObject::disable (0x3165b0); the walk goes on
        // with its list successor (the caller's walk).
        need(o, "GameObjectManager::despawn 0x316579");
        despawned = true;
        return nullptr;
    }
    std::size_t vehicleCount() override { proximityOnly("GS3DStuff vehicle vector"); }
    RetailGs3dObject vehicle(std::size_t) override { proximityOnly("GS3DStuff vehicle vector"); }
    std::size_t pickableCount() override { proximityOnly("GS3DStuff pickable vector"); }
    RetailGs3dObject pickable(std::size_t) override { proximityOnly("GS3DStuff pickable vector"); }
    bool isDoorClear(RetailGs3dObject, bool) override { proximityOnly("Vehicle::isDoorClear 0x30a731"); }
    bool hudIsNearShop() override { proximityOnly("CHudManager::isNearShop 0x323a45"); }
    void hudNearCar() override { proximityOnly("CHudManager::nearCar 0x323aa5"); }
    void hudNotNearCar() override { proximityOnly("CHudManager::notNearCar 0x323a8d"); }
    bool isInCinematic() override { proximityOnly("ScriptManager::isInCinematic 0x33d04d"); }
    void pickup(RetailGs3dObject) override { proximityOnly("Item::pickup 0x2fcff9"); }

private:
    const CityFightNpcDespawnView& view;
    CityFightNpcObject& object;

    const CityFightNpcDespawnView& need(RetailGs3dObject o, const char* callee) const
    {
        if (o != &object)
            throw std::logic_error(std::string("GS3DStuff::checkForDespawn read ") + callee + " of an object other than the "
                                   "fight NPC " + object.name() + ".");
        return view;
    }
    [[noreturn]] static void notCar(const char* callee)
    {
        throw std::logic_error(std::string("GS3DStuff::checkForDespawn read ") + callee + " of a fight NPC (s_type 5).");
    }
    [[noreturn]] static void proximityOnly(const char* callee)
    {
        throw std::logic_error(std::string(callee) + " is a checkVehicleProximity / checkPickableProximity read, not a "
                               "checkForDespawn one.");
    }
};
} // namespace

CityPlayback::FightNpcDespawn CityPlayback::checkFightNpcForDespawn(const CityOpening& opening,
                                                                     const CitySpawnCenters& centers,
                                                                     const CityListZeroObject& npc)
{
    if (!player) throw std::logic_error("OG-418: a fight NPC's checkForDespawn without the player (PlayerTest::GetPlayer).");
    CityFightNpcDespawnView view;
    const CityActor* actor = nullptr;
    std::string name;
    if (npc.kind == CityListZeroObject::Kind::payphoneAttacker) {
        if (!payphoneAttack) throw std::logic_error("OG-418: the payphone attacker's list-0 visit without its ActorAttack.");
        if (payphoneOpponentDisabled) return FightNpcDespawn::kept; // disabled: no longer in list 0
        name = payphoneAttack->attacker;
        actor = meleeActorNamed(opening, name);
        view.flags4 = actor && actor->npcRecord ? cityScriptCharacterFlags4(actor->npcRecord->flags4, payphoneDisablePending) : 0;
        view.dead = payphoneOpponentHealth <= 0;
        view.position = payphonePursuer ? &payphonePursuer->position : nullptr;
        view.flags356 = payphoneMelee.flags356;
    } else if (npc.kind == CityListZeroObject::Kind::fightOpponent) {
        actor = &opening.actors.at(npc.index);
        name = actor->name;
        const auto found = locoOpponents.find(name);
        if (found == locoOpponents.end())
            throw std::logic_error("OG-418: the fight opponent " + name + " is in list 0 without its CityPlayback entry.");
        const auto& opponent = found->second;
        if (opponent.disabled) return FightNpcDespawn::kept; // disabled: no longer in list 0
        view.flags4 = actor->npcRecord ? cityScriptCharacterFlags4(actor->npcRecord->flags4, opponent.disablePending) : 0;
        view.dead = opponent.health <= 0;
        view.position = &opponent.pose.position;
        view.flags356 = opponent.melee.flags356;
    } else {
        throw std::logic_error("OG-418: CityPlayback::checkFightNpcForDespawn reached a list-0 object that is no fight NPC.");
    }
    // NPC::Load 0x2fe6c1 (LevelObject::Load's word, unknown72[0] at +428). Every fight NPC has its record
    // (city_assets: "Missing retail fight actor NPC record" at load).
    if (!actor || !actor->npcRecord)
        throw std::logic_error("OG-418: the fight NPC " + name + " has no NPC record (LevelObject::Load's +4).");
    view.state428 = actor->npcRecord->fields[0];
    view.player = vehicle && vehicle->occupied ? vehicle->position : player->position;
    view.outerCenterCiv = centers.outerCenter(5);
    CityFightNpcObject object(name);
    CityFightNpcDespawnWorld world(view, object);
    retailGs3dCheckForDespawn(world, &object); // 0x2e0880
    if (world.positionMissing) return FightNpcDespawn::noPosition;
    if (!world.despawned) return FightNpcDespawn::kept;
    disableFightNpc(opening, npc);
    return FightNpcDespawn::despawned;
}

void CityPlayback::disableFightNpc(const CityOpening& opening, const CityListZeroObject& npc)
{
    if (npc.kind == CityListZeroObject::Kind::payphoneAttacker) {
        payphoneDisablePending = false;
        payphoneOpponentDisabled = true;
    } else if (npc.kind == CityListZeroObject::Kind::fightOpponent) {
        auto& opponent = locoOpponents.at(opening.actors.at(npc.index).name);
        opponent.disabled = true;
        opponent.disablePending = false;
    } else {
        throw std::logic_error("OG-418: CityPlayback::disableFightNpc reached a list-0 object that is no fight NPC.");
    }
}

// OG-650: the walk is retailNearestFreeParkedCarPoint (world_host_script_manager.h), shared with the retail session.
std::optional<size_t> cityNearestFreeParkedCarPoint(const CitySpawnScheduler& scheduler, const std::array<float, 3>& from,
                                                    const std::vector<CitySpawnNeighbor>& objects)
{
    struct Roots {
        const CitySpawnScheduler& scheduler;
        const std::vector<CitySpawnNeighbor>& objects;
        size_t count() const { return scheduler.pointCount(); }
        bool parkedCar(size_t i) const { return scheduler.group(scheduler.point(i).group).objectType == 11; }
        std::array<float, 3> position(size_t i) const { return scheduler.point(i).position; }
        bool hasCloseNeighbors(size_t i) const { return citySpawnPointHasCloseNeighbors(scheduler.point(i).position, objects); }
    };
    return retailNearestFreeParkedCarPoint(Roots{scheduler, objects}, from);
}

// OG-650: the block is retailRelocateLastUsedVehicle (world_host_script_manager.h), shared with the retail session.
CityLastUsedCarRelocation cityRelocateLastUsedCar(CityVehiclePose& car, bool named, bool released, int32_t missionState,
                                                  const CitySpawnScheduler& scheduler, const std::array<float, 3>& from,
                                                  const std::vector<CitySpawnNeighbor>& objects)
{
    struct World {
        CityVehiclePose& car;
        bool isNamed, isReleased;
        int32_t mission;
        const CitySpawnScheduler& scheduler;
        const std::array<float, 3>& from;
        const std::vector<CitySpawnNeighbor>& objects;
        bool sceneNodeVisible() const { return true; } // a CityVehiclePose that exists is drawn (city_view.h)
        bool hasDriver() const { return car.occupied; }
        int32_t missionState() const { return mission; }
        bool named() const { return isNamed; }
        bool released() const { return isReleased; }
        std::optional<size_t> nearestFreePoint() const { return cityNearestFreeParkedCarPoint(scheduler, from, objects); }
        void place(size_t best) const
        {
            if (!car.physics) return; // CityLastUsedCarRelocation::noVehicle below
            const auto& point = scheduler.point(best);
            auto position = point.position;                  // the point's +4..+0xc
            position[2] = car.physics->height(position);     // 0x33f46e
            car.physics->place(position, authoredPoseYaw(point.rotation[2])); // 0x33f47c SetRotation(+0x10), 0x33f48a SetPosition
            const auto frame = car.physics->frame();
            car.position = frame.position;
            car.yaw = frame.yawDegrees;
            if (car.physicsSync) {
                car.physicsSync->position = car.position;
                car.physicsSync->yaw = car.yaw;
            }
        }
    };
    switch (retailRelocateLastUsedVehicle(World{car, named, released, missionState, scheduler, from, objects})) {
    case RetailLastUsedVehicleRelocation::driverInMission: return CityLastUsedCarRelocation::driverInMission;
    case RetailLastUsedVehicleRelocation::notReleased: return CityLastUsedCarRelocation::notReleased;
    case RetailLastUsedVehicleRelocation::noFreePoint: return CityLastUsedCarRelocation::noFreePoint;
    case RetailLastUsedVehicleRelocation::relocated:
        return car.physics ? CityLastUsedCarRelocation::relocated : CityLastUsedCarRelocation::noVehicle;
    case RetailLastUsedVehicleRelocation::hidden: break; // sceneNodeVisible is true
    }
    throw std::logic_error("cityRelocateLastUsedCar: the relocation of a drawn car ended as hidden.");
}

namespace {
// OG-453: the Player side of PlayerTest::attack 0x305a1d's melee tail (retailPlayerAttackMelee) on the city player:
// `npc` is MeleeNpc over the player's body (Character::punch / kick / isTargetInRange / goToIdle on the Player through
// the same retailCharacter* functions the fight NPCs run). The tail reads Character::isDown of the target only; every
// other row is off this path and throws.
class MeleePlayerAttack final : public RetailPlayerAttackSelf, public RetailPlayerAttackWorld {
public:
    // OG-496: `locked` is PlayerTest +0x162 (targetLocked) as the caller's lock holds it after acquireTarget.
    MeleePlayerAttack(MeleeNpc& player, std::function<bool()> locked = {}) : npc(player), locked(std::move(locked)) {}
    RetailCharacterCombatContext context() { return npc.context().characterContext(); }

    // ---- RetailPlayerAttackSelf
    RetailCombatObject self() override { return npc.combatSelf(); }
    RetailCombatPoint position() override { return npc.combatPosition(); }
    RetailCombatObject target() override { return npc.combatTarget(); }
    void setTarget(RetailCombatObject) override { meleeUnported("PlayerTest::_SetTarget (the player's attack)"); }
    void requestLock() override { meleeUnported("PlayerTest +0x161 (the player's attack)"); }
    bool targetLocked() override
    {
        if (!locked) meleeUnported("PlayerTest +0x162 (the player's attack)");
        return locked();
    }
    // OG-496: PlayerTest::isFacingTarget 0x3025cd (RetailPlayerObject::isFacingTarget): _GetTarget()->GetPosition minus
    // the player's position and the player's front, each with z = 0 and normalised; facing when their dot is above
    // 0.9f. The original dereferences a NULL target.
    bool isFacingTarget() override
    {
        const auto target = npc.combatTarget();
        if (!target) meleeUnported("PlayerTest::isFacingTarget 0x3025cd with no target (original NULL dereference)");
        auto direction = add(npc.objectPosition(target), scale(npc.combatPosition(), -1));
        direction[2] = 0.f;
        direction = retailSceneNormalizeVector(direction);
        auto front = npc.combatFront();
        front[2] = 0.f;
        front = retailSceneNormalizeVector(front);
        return front[0] * direction[0] + front[1] * direction[1] + front[2] * direction[2] > 0.9f;
    }
    std::uint32_t movementFlags() override { return npc.combatFlags240(); }
    std::size_t photoTargetCount() override { meleeUnported("PlayerTest photo targets (the player's attack)"); }
    RetailCombatObject photoTarget(std::size_t) override { meleeUnported("PlayerTest photo targets (the player's attack)"); }
    void ready(float speed) override { retailCharacterReady(context(), speed); } // Character::ready 0x2f26ad
    bool kick() override { return retailCharacterKick(context()); }   // Character::kick 0x2f6fb9
    bool punch() override { return retailCharacterPunch(context()); } // Character::punch 0x2f710d
    bool isTargetInRange(float range, float cone) override
    {
        return retailCharacterIsTargetInRange(context(), range, cone); // Character::isTargetInRange 0x2f3d41
    }
    // OG-504: PlayerTest::snipe 0x30577d's Character::showBloodSplash 0x2f30d5 on the Player at the hit point.
    void showBloodSplash(const RetailCombatPoint& point) override
    {
        retailCharacterShowBloodSplash(context(), point);
    }
    void goToIdle() override { npc.combatGoToIdle(); } // Character::goToIdle 0x2f1cfd
    // OG-496: PlayerTest::shoot 0x303b6d: Character::shoot(this + 4) 0x2f55d1 (retailCharacterShoot over the player's
    // gun); when it fired, EventManager::raise(EvPlayer(22, 2)) on Application +0x38 (0x303b98: the renderer's
    // receivers, CityPlayback::playerEvent) and 1, else 0.
    bool shoot(float speed, bool pressed) override
    {
        auto& playback = npc.playback;
        if (!npc.combatShoot(speed, pressed)) return false;
        ++playback.playerShots;
        if (!playback.playerEvent)
            throw std::logic_error("OG-496: PlayerTest::shoot's EvPlayer(22, 2) without the renderer's receivers.");
        playback.playerEvent(2);
        return true;
    }

    // ---- RetailPlayerAttackWorld
    // OG-504: PlayerTest::snipe 0x30577d reads only the hit's vt+0x50 getHealth (MeleeNpc::objectHealth: a Character's
    // health, a car's Vehicle health) through this view; the list walk is getAttackableTarget's (off this path).
    RetailAttackableTargetWorld& targets() override { return targetHealth; }
    bool isDying(RetailCombatObject) override { meleeUnported("Character::isDying (the player's attack)"); }
    std::int32_t npcCategory428(RetailCombatObject) override { meleeUnported("NPC +428 (the player's attack)"); }
    RetailCombatPoint front(RetailCombatObject) override { meleeUnported("GetFront (the player's attack)"); }
    bool isDown(RetailCombatObject object) override // Character::isDown 0x2f1581: +124 is -1 or 162
    {
        const auto animation = npc.objectAnimation(object);
        return animation == -1 || animation == 162;
    }
    void photographed(RetailCombatObject) override { meleeUnported("photographed (the player's attack)"); }
    bool isEnabled(RetailCombatObject) override { meleeUnported("LevelObject::isEnabled (the player's attack)"); }
    bool canSeeLevelObject(RetailCombatObject, RetailCombatObject, RetailCombatPoint&) override
    {
        meleeUnported("LevelObject::canSeeLevelObject (the player's attack)");
    }
    // OG-504: PlayerTest::snipe's LevelObject::CastRay(start, direction, point, normal, object, true) 0x3179d5 on the
    // Player (MeleeNpc's per-ray world, the `detailed` mesh test for a non-pedestrian owner's node).
    bool castRay(RetailCombatObject self, const RetailCombatPoint& start, const RetailCombatPoint& direction,
                 RetailCombatPoint& point, RetailCombatPoint& normal, RetailCombatObject& object, bool detailed) override
    {
        MeleeObject hit = nullptr;
        const bool clear = npc.castRay(static_cast<MeleeObject>(self), start, direction, point, normal, hit, detailed);
        object = hit;
        return clear;
    }
    // OG-504: CameraManager +0x10, the renderer's camera (CityPlayback::snipingHooks.cameraMode).
    std::int32_t cameraMode() override
    {
        const auto& hook = npc.playback.snipingHooks.cameraMode;
        if (!hook) meleeUnported("CameraManager +0x10 (PlayerTest::attack 0x305a1d's sniper test) without the renderer's camera");
        return hook();
    }
    std::int32_t cameraFov() override { meleeUnported("CameraManager::getFOV (the player's attack)"); }
    void hudMessage(std::int32_t, std::int32_t, std::int32_t) override { meleeUnported("Message::setMessage (attack)"); }
    // OG-504: PlayerTest::onObjectKilled 0x304c05 of a Character or car PlayerTest::snipe killed: the NPC branch
    // (retailPlayerOnKilledNpc over NPC +428 and LevelObject +4: cityPlayerOnNpcKilled) or the Vehicle branch (EvPlayer(22)
    // with flags4 & 0x80 ? (Vehicle +240 == 3 ? 7 : 0) : 1, as retailPlayerOnObjectKilled), through the renderer's
    // receivers (CityPlayback::playerEvent).
    void onObjectKilled(RetailCombatObject target) override
    {
        auto& playback = npc.playback;
        const auto object = static_cast<MeleeObject>(target);
        if (const auto car = npc.carObject(object)) {
            if (!car->live)
                throw std::logic_error("OG-504: PlayerTest::onObjectKilled of a car that left the vehicle world.");
            if (!playback.playerEvent)
                throw std::logic_error("OG-504: PlayerTest::onObjectKilled's EvPlayer(22) without the renderer's receivers.");
            const auto flags = car->live->flags();
            playback.playerEvent(flags & 0x80u ? (car->live->kind240() == 3 ? 7 : 0) : 1);
            return;
        }
        const auto b = npc.need(object);
        if (b.player) throw std::logic_error("OG-504: PlayerTest::onObjectKilled of the Player.");
        if (b.pedestrian) {
            const auto& pedestrian = cityPedestrianOf(playback, b);
            cityPlayerOnNpcKilled(playback, cityPedestrianRecord(pedestrian).fields[0], b.melee->flags4);
            return;
        }
        if (!b.actor->npcRecord)
            throw std::logic_error("OG-504: PlayerTest::onObjectKilled of " + b.name + " without its NPC record.");
        cityPlayerOnNpcKilled(playback, b.actor->npcRecord->fields[0], b.melee->flags4);
    }
    RetailCombatObject lockTarget() override { meleeUnported("Lock::getInstance ->target (the player's attack)"); }
    void lockSetTarget(RetailCombatObject) override { meleeUnported("Lock::setTarget (the player's attack)"); }
    // OG-504: PlayerTest::snipe's EventManager::raise(EvPlayer(22, 2)) 0x3058de (the renderer's receivers).
    void raisePlayerEvent(std::int32_t code) override
    {
        if (!npc.playback.playerEvent)
            throw std::logic_error("OG-504: PlayerTest::snipe's EvPlayer(22, 2) without the renderer's receivers.");
        npc.playback.playerEvent(code);
    }
    // OG-504: WeaponManager::getCurrentWeapon 0x3314b9 (Application +0x50): the Player's sniper, bound for the call
    // (MeleeGun::withPlayerWeapon: its Weapon.cpp callees); getAmmo(type, -1) 0x331409 and the reserve store of the
    // same WeaponManager.
    RetailWeaponState* currentWeapon() override
    {
        if (!weapon) meleeUnported("WeaponManager::getCurrentWeapon (the player's attack) without the bound sniper");
        return weapon;
    }
    std::int32_t ammo(std::int32_t type) override { return ammoStore().getAmmo(type); }
    RetailWeaponAmmo& ammoStore() override
    {
        auto* manager = npc.playback.playerArmory ? npc.playback.playerArmory->weaponManager() : nullptr;
        if (!manager) meleeUnported("the WeaponManager ammo store (Application +0x50 is NULL)");
        return manager->ammunitionStore();
    }
    RetailWeaponState* characterWeapon(RetailCombatObject) override { meleeUnported("getWeapon (the player's attack)"); }
    std::int32_t characterAccuracy(RetailCombatObject) override { meleeUnported("Character +252 (the player's attack)"); }
    RetailCombatObject vehicleDriver(RetailCombatObject) override { meleeUnported("Vehicle +0x2b8 (the player's attack)"); }

    RetailWeaponState* weapon = nullptr; // OG-504: the bound current Weapon (snipe)

private:
    MeleeNpc& npc;
    std::function<bool()> locked;
    // OG-504: the hit's getHealth for PlayerTest::snipe (targets().health); the other rows are getAttackableTarget's.
    struct TargetHealth final : RetailAttackableTargetWorld {
        MeleeNpc& npc;
        explicit TargetHealth(MeleeNpc& n) : npc(n) {}
        RetailCombatObject firstObject() override { meleeUnported("GameObjectManager::GetFirst (PlayerTest::snipe)"); }
        RetailCombatObject nextObject(RetailCombatObject) override { meleeUnported("LevelObject +12 (PlayerTest::snipe)"); }
        std::int32_t category(RetailCombatObject) override { meleeUnported("s_type (PlayerTest::snipe's target view)"); }
        std::uint32_t flags4(RetailCombatObject) override { meleeUnported("LevelObject +4 (PlayerTest::snipe's target view)"); }
        bool isDead(RetailCombatObject) override { meleeUnported("vt+0x54 (PlayerTest::snipe's target view)"); }
        // PlayerTest::snipe reads it only after Character::shooted (a hit on a Character or a car): counted as a hit.
        std::int32_t health(RetailCombatObject object) override
        {
            ++npc.playback.playerSnipeHits;
            return npc.objectHealth(static_cast<MeleeObject>(object));
        }
        RetailCombatPoint position(RetailCombatObject) override { meleeUnported("vt+0x30 (PlayerTest::snipe's target view)"); }
        std::optional<std::int32_t> faction(RetailCombatObject) override { meleeUnported("NPC +424 (PlayerTest::snipe)"); }
        std::uint32_t flags356(RetailCombatObject) override { meleeUnported("NPC +356 (PlayerTest::snipe)"); }
        RetailCombatObject target260(RetailCombatObject) override { meleeUnported("Character +260 (PlayerTest::snipe)"); }
        std::int32_t weaponRange(RetailCombatObject) override { meleeUnported("getRange (PlayerTest::snipe)"); }
        std::int32_t weaponType(RetailCombatObject) override { meleeUnported("getWeaponType (PlayerTest::snipe)"); }
        RetailCombatObject player() override { meleeUnported("PlayerTest::GetPlayer (PlayerTest::snipe's target view)"); }
        const RetailFactions& factions() override { meleeUnported("Factions::s_factions (PlayerTest::snipe)"); }
        bool isVisibleOnScreen(RetailCombatObject) override { meleeUnported("isVisibleOnScreen (PlayerTest::snipe)"); }
    } targetHealth{npc};
};
} // namespace

void CityPlayback::spawnFightOpponent(const CityOpening& opening, const CityTerrain& terrain,
                                      const CityCinematicPlacement& placement, bool attacking)
{
    const auto actor = std::find_if(opening.actors.begin(), opening.actors.end(), [&](const auto& entry) {
        return entry.payphoneOnly && entry.name == placement.actor;
    });
    if (actor == opening.actors.end() || !actor->npcHealth)
        throw std::logic_error("Missing retail fight actor definition.");
    CityFightOpponent opponent{CityPlayerPose{placement.position, authoredPoseHeading(placement.rotationDegrees)}};
    opponent.health = *actor->npcHealth;
    opponent.faction = actor->npcFaction; // OG-181: NPC::Load's +424
    opponent.attacking = attacking;
    // OG-415: LevelObject +4 from the record (NPC::applyDamage's bit 2) and Enable 0x33b490's +360 search origin.
    if (actor->npcRecord) opponent.melee.flags4 = actor->npcRecord->flags4;
    opponent.melee.searchOrigin = placement.position;
    if (const auto ground = terrain.groundContact(opponent.pose.position)) {
        opponent.pose.position[2] = ground->height;
        opponent.pose.groundTriangle = ground->triangle;
    }
    // OG-480: Enable 0x33b490 -> LevelObject::enable 0x316faa -> GameObjectList::Add 0x314b0c appends it to list 0.
    opponent.listZeroAdded = nextListZeroAdd();
    locoOpponents.insert_or_assign(placement.actor, std::move(opponent));
    // OG-423: Enable 0x33b490 -> AIManager::addAI(NPC*, 0) 0x340455 for an NPC whose +428 is neither -1 nor 6 (the
    // fight records: +428 5, GuardController 0x3420cc in state 3: clearOnAlert, goToIdle, SetTarget(Player),
    // +356 |= 0x80). A respawn drops the NPC's earlier controller first.
    if (fightAi) fightAi->remove(*this, opening, terrain, placement.actor);
    if (actor->npcRecord) {
        const auto category = actor->npcRecord->fields[0];
        if (category != -1 && category != 6) {
            if (!fightAi) fightAi = std::make_shared<CityFightAi>(aiManager());
            fightAi->add(*this, opening, terrain, placement.actor);
        }
    }
}

void CityPlayback::followSpiedTarget(const CityOpening& opening, const CityTerrain& terrain, std::string_view name,
                                     const std::array<float, 3>* position)
{
    if (!position) {
        for (auto it = locoOpponents.begin(); it != locoOpponents.end();) {
            if (!it->second.spied || (!name.empty() && it->first != name)) {
                ++it;
                continue;
            }
            if (locoLockTarget == it->first) locoLockTarget.reset();
            it = locoOpponents.erase(it);
        }
        return;
    }
    auto found = locoOpponents.find(name);
    if (found != locoOpponents.end() && !found->second.spied)
        throw std::logic_error("OG-697: the SpyTarget " + std::string(name) + " is a fight NPC already.");
    if (found == locoOpponents.end()) {
        const auto* actor = meleeActorNamed(opening, name);
        if (!actor || !actor->npcHealth || !actor->npcRecord)
            throw std::logic_error("OG-697: the SpyTarget " + std::string(name) + " has no NPC record.");
        CityFightOpponent npc{CityPlayerPose{*position, 0}};
        npc.health = *actor->npcHealth;
        npc.faction = actor->npcFaction;
        npc.attacking = false;
        npc.spied = true;
        npc.melee.flags4 = actor->npcRecord->flags4; // LevelObject +4: NPC::applyDamage's bit 2
        npc.listZeroAdded = nextListZeroAdd();
        found = locoOpponents.emplace(std::string(name), std::move(npc)).first;
        if (characterBodies) characterBodies->released.erase(found->first);
    }
    auto& pose = found->second.pose;
    pose.position = *position;
    if (const auto ground = terrain.groundContact(pose.position)) pose.groundTriangle = ground->triangle;
}

void CityPlayback::setNpcWeapon(const CityOpening& opening, const CityTerrain& terrain, std::string_view name,
                                int32_t type)
{
    npcWeaponTypes.insert_or_assign(std::string(name), type);
    std::optional<MeleeBody> body;
    if (const auto opponent = locoOpponents.find(name); opponent != locoOpponents.end())
        body = MeleeBody{&opponent->second.melee, &opponent->second.pose, &opponent->second.health,
                         meleeActorNamed(opening, name), &opponent->second, std::string(name), false};
    else if (payphoneAttack && payphoneAttack->attacker == name && payphonePursuer)
        body = MeleeBody{&payphoneMelee, &*payphonePursuer, &payphoneOpponentHealth, meleeActorNamed(opening, name),
                         nullptr, std::string(name), false};
    if (!body || !body->actor || !body->actor->npcRecord || !opening.payphone) return;
    MeleeNpc npc(*this, opening, terrain, *body);
    if (npc.weapon().weaponType() != 0) npc.gun.create(0); // SetWeapon: RemoveAndDestroy(weapon), createWeapon(0)
    retailNpcEquipWeapon(npc.context(), false, false);
}

void CityPlayback::fightNpcNotifyAttacked(const CityOpening& opening, const CityTerrain& terrain, std::string_view name)
{
    std::optional<MeleeBody> body;
    if (const auto opponent = locoOpponents.find(name); opponent != locoOpponents.end())
        body = MeleeBody{&opponent->second.melee, &opponent->second.pose, &opponent->second.health,
                         meleeActorNamed(opening, name), &opponent->second, std::string(name), false};
    else if (payphoneAttack && payphoneAttack->attacker == name && payphonePursuer)
        body = MeleeBody{&payphoneMelee, &*payphonePursuer, &payphoneOpponentHealth, meleeActorNamed(opening, name),
                         nullptr, std::string(name), false};
    if (!body || !body->actor)
        throw std::logic_error("OG-509: NPC::notifyAttacked 0x2fed45 of " + std::string(name) +
                               ", which is no CityPlayback fight NPC.");
    MeleeNpc world(*this, opening, terrain, *body);
    meleeNotifyAttacked(world, *body, nullptr); // a NULL source: no SetTarget (0x2fed4e), then EvNPC 9
}

size_t CityPlayback::scratchVehicleShapes(const CityActor& actor, const CityTerrain& terrain,
                                          const std::array<float, 3>& position, float yaw,
                                          std::optional<size_t> groundTriangle, int32_t health, float lowerX,
                                          float lowerY, float upperX, float upperY)
{
    if (!terrain.heightmap)
        throw std::runtime_error("unbound: Vehicle::CreateBody 0x30fac9 (the terrain has no retail heightmap: "
                                 "PhysicAttributes::s_world)");
    if (!actor.vehicleRecord)
        throw std::runtime_error("unbound: Vehicle::Load 0x30ff41 (the vehicle actor " + actor.name +
                                 " has no Structs::Car record)");
    auto& context = *terrain.heightmap;
    // InitWorld 0x31a951's world (its bounds and ground body) with the same ContactListener / ContactFilter kind, on the
    // heap (OG-488: its b2World), and a CityVehicleWorld of its own: the Vehicle's bodies exist only for this query.
    const auto scratch = std::make_unique<RetailPhysicAttributesWorld>();
    CityVehicleWorld cars;
    scratch->initWorld(cars.listener(), cars.filter());
    size_t count = 0;
    {
        CityVehiclePhysics car(actor, *actor.vehicleRecord, context.heightTerrain(), context.navigation,
                               scratch->world(), cars, position, yaw, cityGroundRef(terrain, groundTriangle), health);
        const auto owners = retailExplosionQueryOwners(
            scratch->world(), lowerX, lowerY, upperX, upperY, [](const RetailPhysicsOwnerState& owner) {
                return reinterpret_cast<RetailEffectObject>(const_cast<RetailPhysicsOwnerState*>(&owner));
            });
        for (const auto token : owners)
            if (token && cars.vehicleOfOwner(*reinterpret_cast<const RetailPhysicsOwnerState*>(token)) == &car.vehicle())
                ++count;
    }
    return count;
}

std::optional<int32_t> CityPlayback::npcFaction(const CityOpening& opening, std::string_view name) const
{
    if (const auto opponent = locoOpponents.find(name); opponent != locoOpponents.end() && opponent->second.faction)
        return opponent->second.faction;
    for (const auto& actor : opening.actors)
        if (actor.name == name && actor.npcFaction) return actor.npcFaction;
    return std::nullopt;
}

namespace {
// OG-422: BulletTraceManager::OnAnimate 0x2f064d (the scene's animate pass after the frame's updates).
void animateCityBulletTraces(CityPlayback& playback)
{
    if (!playback.bulletTraces) return;
    playback.bulletTraces->view = playback.bulletTraceView; // OG-431: the renderer's impact scenes
    playback.bulletTraces->manager.onAnimate();
}
} // namespace

void CityPlayback::updateLocoFight(const CityOpening& opening, const CityTerrain& terrain, double deltaMs)
{
    if (!player || !opening.payphone) return;
    // OG-415: GS3DStuff hands each update its whole-millisecond elapsed time; the AI's real time advances with it.
    const auto elapsed = static_cast<int32_t>(std::clamp(deltaMs, 0., 1000.));
    meleeRealTimeMs += static_cast<uint32_t>(elapsed);
    // OG-504: updateAnim's branch. OG-639: the bit also holds startDriving's hideMesh (playerTestHideMesh), so the seated
    // frames between case 5 and the exit press skip it too, as 0x304f92 skips 0x30539a.
    if (!playerMeshHidden()) updatePlayerReaction(*this, opening, terrain, elapsed);
    updateFightNpcs(opening, terrain, deltaMs, false);
    animateCityBulletTraces(*this);
}

// OG-477: PlayerTest::Update's melee part (0x2e08a4), after the list-0 walk's NPC::Update (updateFightNpcs) and the
// player's attack input (punchLocoOpponent / punchPayphoneOpponent). The frame's clock was advanced by updateFightNpcs.
void CityPlayback::updatePlayerFight(const CityOpening& opening, const CityTerrain& terrain, double deltaMs)
{
    if (!player || !opening.payphone) return;
    // OG-504: updateAnim (0x30539a) is on the on-foot branch only, not on the hidden-mesh one (sniping). OG-614: CityRender
    // ran it before this frame's world step (updatePlayerAnimation).
    if (!playerMeshHidden() && !playerAnimationBeforeWorldStep)
        updatePlayerReaction(*this, opening, terrain, static_cast<int32_t>(std::clamp(deltaMs, 0., 1000.)));
    animateCityBulletTraces(*this);
}

void CityPlayback::updatePlayerAnimation(const CityOpening& opening, const CityTerrain& terrain, double deltaMs)
{
    if (!playerAnimationBeforeWorldStep)
        throw std::logic_error("OG-614: updatePlayerAnimation without CityRender's updateAnim before the world step.");
    // OG-626: the world's frame count as updateAnim runs (also on the hidden-mesh branch, which CControlManager::update
    // follows too: 0x304f92 goes on to 0x304fc2).
    animationFrameMarked = true;
    animationWorldFrames = terrain.heightmap ? std::optional{terrain.heightmap->vehicleWorld().frames()} : std::nullopt;
    // OG-639: not on the hidden-mesh path, sniping or (startDriving's hideMesh, playerTestHideMesh) seated.
    if (!player || !opening.payphone || playerMeshHidden()) return;
    const auto elapsed = static_cast<int32_t>(std::clamp(deltaMs, 0., 1000.));
    updatePlayerReaction(*this, opening, terrain, elapsed);
    if (itemDrops) // OG-668: PlayerTest::Update's setPosition (0x3053bc..0x3053e2) follows updateAnim with +156
        itemDrops->playerRootHeight(meleeRootHeight156(
            MeleeBody{&playerCombat, &*player, &playerHealth, &openingPlayer(opening), nullptr, "Player", true}));
    cityPlayerGuardStickRun(*this, terrain, elapsed); // OG-622
}

void CityPlayback::requireControlUpdateBeforeWorldStep(const CityTerrain& terrain)
{
    if (!controlUpdateBeforeWorldStep) return;
    if (!playerAnimationBeforeWorldStep)
        throw std::logic_error("OG-626: CControlManager::update before the world step without updateAnim before it.");
    if (!animationFrameMarked)
        throw std::logic_error("OG-626: CControlManager::update ran with no updateAnim (updatePlayerAnimation) before it "
                               "in this frame.");
    animationFrameMarked = false;
    const auto frames = terrain.heightmap ? std::optional{terrain.heightmap->vehicleWorld().frames()} : std::nullopt;
    if (frames != animationWorldFrames)
        throw std::logic_error("OG-626: CControlManager::update ran after the frame's world step (b2World::Step "
                               "0x2e095a follows it in GS3DStuff::update).");
}

bool CityPlayback::updatePlayerDeath(const CityOpening& opening, const CityTerrain& terrain, bool seated)
{
    const auto flags = playerCombat.movementFlags;
    // OG-700, a deliberate deviation (PLAYER.md): a player whose health reached 0 in the last frames before he sits takes
    // the death clip into the seat, where updateAnim does not run (0x304f92) and the clip never ends. He is dead at once,
    // as Character::die(false) makes a seated player; the original leaves him there without a failure.
    if (player && seated && playerHealth <= 0 && (flags & 0x6000u) == 0x2000u) {
        playerCombat.movementFlags = (flags & ~0x2000u) | 0x4000u;
        return false;
    }
    // 0x304f7a / 0x304f7e: +0xf0 0x4000 set goes to the wanted test (0x30501e), 0x2000 set past the branch; 0x305060:
    // health (+0xe0) > 0 goes past it.
    if (!player || (flags & 0x4000u) || (flags & 0x2000u) || playerHealth > 0) return false;
    // 0x30506c: Character::isInHitByCarAnimation 0x2f1675 (17..21) defers the death to the clip's end.
    if (static_cast<uint32_t>(playerCombat.clock.animation) - 17u <= 4u) return false;
    if (!opening.payphone)
        throw std::logic_error("OG-565: PlayerTest::Update's Character::die of the player without the opening's player "
                               "Character (CityOpening::payphone).");
    MeleeNpc self(*this, opening, terrain,
                  MeleeBody{&playerCombat, &*player, &playerHealth, &openingPlayer(opening), nullptr, "Player", true});
    // 0x30507c..0x305092 / 0x305706..0x305716: die(false) for a seated player (+0xf0 0x400 and vt+0xbc getVehicle) or
    // with +384 (Character::hitByCar's flag), else die(true) (the clip 175 / 86 and +240 0x2000).
    self.npcCharacterDie(!(seated || playerHitByCar));
    ++playerDeaths;
    // 0x305094..0x3050a4 / 0x305748: lrand48() % 2 (signed); 0 plays 138 (0x30573c), 1 plays 127 (0x3050da).
    if (!random48) throw std::logic_error("OG-565: PlayerTest::Update's death lrand48 without the application lrand48.");
    const auto choice = static_cast<std::int32_t>(random48->lrand48()) % 2;
    playerDeathSound = choice == 0 ? 138 : choice == 1 ? 127 : -1; // the caller plays it (RetailAudio::play)
    return true;
}

// OG-477: the fight NPCs' NPC::Update in the list-0 walk (GS3DStuff::update 0x2e0b44): the payphone attacker and every
// fight opponent. `advanceClock`: the frame's elapsed time advances the melee clock first (false: the caller did).
void CityPlayback::advanceMeleeClock(double deltaMs)
{
    meleeRealTimeMs += static_cast<uint32_t>(std::clamp(deltaMs, 0., 1000.));
}

void CityPlayback::updateFightNpcs(const CityOpening& opening, const CityTerrain& terrain, double deltaMs,
                                   bool advanceClock)
{
    if (!player || !opening.payphone) return;
    if (advanceClock) advanceMeleeClock(deltaMs);
    // OG-480: the payphone attacker, then the fight opponents in actor order (the order before the list-0 walk's Add
    // order; updateLocoFight and the unit tests keep it).
    std::vector<CityListZeroObject> npcs;
    fightNpcObjects(opening, npcs);
    for (const auto& npc : npcs) updateFightNpc(opening, terrain, deltaMs, npc);
}

// OG-697: without a SpyTarget's target, whom the mission's scene moves.
void CityPlayback::fightNpcObjects(const CityOpening& opening, std::vector<CityListZeroObject>& objects) const
{
    if (!player || !opening.payphone) return;
    // OG-418: a disabled payphone attacker (LevelObject::disable: Disable, or the despawn of its Release) left list 0.
    if (payphoneAttack && payphoneAttack->target == "Player" && !payphoneOpponentDisabled) {
        // OG-482: at its Enable's place (payphoneEnabled), not ahead of every SpawnPoint object.
        const auto enabled = payphoneEnabled.find(payphoneAttack->attacker);
        if (enabled == payphoneEnabled.end())
            throw std::logic_error("OG-482: the payphone attacker " + payphoneAttack->attacker +
                                   " attacks with no Enable (LevelObject::enable 0x316f55) giving its list-0 place.");
        objects.push_back({enabled->second, CityListZeroObject::Kind::payphoneAttacker, 0});
    }
    for (size_t index = 0; index < opening.actors.size(); ++index) {
        const auto& actor = opening.actors[index];
        const auto entry = locoOpponents.find(actor.name);
        if (!actor.payphoneOnly || entry == locoOpponents.end() || entry->second.disabled || entry->second.spied) continue;
        objects.push_back({entry->second.listZeroAdded, CityListZeroObject::Kind::fightOpponent, index});
    }
}

void CityPlayback::updateFightNpc(const CityOpening& opening, const CityTerrain& terrain, double deltaMs,
                                  const CityListZeroObject& npc)
{
    if (!player || !opening.payphone) return;
    const auto elapsed = static_cast<int32_t>(std::clamp(deltaMs, 0., 1000.));
    if (npc.kind == CityListZeroObject::Kind::spawnSlot)
        throw std::logic_error("OG-480: a SpawnPoint slot reached CityPlayback::updateFightNpc.");
    // OG-485: the NPC's body (created at its Enable, released at its disable or death) as its NPC::Update reads it: an
    // update that does not reach updateMeleeNpc's NPC::UpdateSceneNode still takes the body's position and, alive,
    // its velocity reset (NPC::Update 0x2ffef4..0x2ffefc, 0x2fffce).
    prepareCharacterBodies(opening, terrain, false);
    struct BodyUpdate {
        CityPlayback& playback;
        CityCharacterBodies::Entry* entry = nullptr;
        ~BodyUpdate()
        {
            if (!entry || entry->updated || !entry->body || !entry->body->alive()) return;
            const auto body = cityCharacterMeleeBody(*entry->owner, *entry);
            if (!body) return;
            entry->sync();
            entry->readBack();
            if (*body->health > 0) entry->body->zeroNpcVelocity();
        }
    } bodyUpdate{*this};
    if (characterBodies) {
        std::string key;
        if (npc.kind == CityListZeroObject::Kind::payphoneAttacker && payphoneAttack)
            key = "payphone:" + payphoneAttack->attacker;
        else if (npc.kind == CityListZeroObject::Kind::fightOpponent)
            key = opening.actors.at(npc.index).name;
        bodyUpdate.entry = key.empty() ? nullptr : characterBodies->find(key);
        if (bodyUpdate.entry) bodyUpdate.entry->updated = false;
    }
    // The payphone attacker: ActorAttack(attacker, Player) 0x33b186: setNextAnimation(-1), NPC::attackTarget(Player).
    if (npc.kind == CityListZeroObject::Kind::payphoneAttacker && payphoneAttack && payphoneAttack->target == "Player") {
        const auto& route = *opening.payphone;
        if (payphoneOpponentHealth == 0) {
            payphoneDefeatMs += std::max(0., deltaMs);
            // OG-487: killed by a car (Character::hitByCar's NPC::die(false): +236 0x4000): NPC::Update goes on over
            // the dead NPC (its car-hit clip to -1, as a fight NPC's below).
            if (payphonePursuer && (payphoneMelee.movementFlags & 0x6000u)) {
                const auto* actor = meleeActorNamed(opening, payphoneAttack->attacker);
                if (!actor || !actor->npcRecord) throw std::logic_error("Missing the payphone attacker's NPC record.");
                updateMeleeNpc(*this, opening, terrain,
                               MeleeBody{&payphoneMelee, &*payphonePursuer, &payphoneOpponentHealth, actor, nullptr,
                                         payphoneAttack->attacker, false},
                               elapsed);
            }
        } else {
            if (!payphonePursuer) {
                const auto* marker = cityPayphonePlacement(route, payphoneAttack->attacker, route.cinematicDurationMs);
                if (marker && marker->visible)
                    payphonePursuer = CityPlayerPose{marker->position, authoredPoseYaw(marker->rotationDegrees[2])};
            }
            if (payphonePursuer) {
                const auto* actor = meleeActorNamed(opening, payphoneAttack->attacker);
                if (!actor || !actor->npcRecord) throw std::logic_error("Missing the payphone attacker's NPC record.");
                MeleeBody body{&payphoneMelee, &*payphonePursuer, &payphoneOpponentHealth, actor, nullptr,
                               payphoneAttack->attacker, false};
                if (!payphoneMelee.attackIssued) {
                    // OG-422: script 17's NPCWeapon (Loco_00, 0) runs before its ActorAttack.
                    for (const auto& [name, type] : route.npcWeapons) setNpcWeapon(opening, terrain, name, type);
                    payphoneMelee.flags4 = actor->npcRecord->flags4;
                    payphoneMelee.clock.nextAnimation = -1;
                    meleeAttackTarget(*this, opening, terrain, body, std::string("Player"));
                    payphoneMelee.attackIssued = true;
                }
                updateMeleeNpc(*this, opening, terrain, body, elapsed);
            }
        }
    }
    if (npc.kind != CityListZeroObject::Kind::fightOpponent) return;
    // One fight opponent (the loop body of updateFightNpcs before OG-480; `return` was `continue`).
    [&] {
        const auto& actor = opening.actors.at(npc.index);
        const auto entry = locoOpponents.find(actor.name);
        if (!actor.payphoneOnly || entry == locoOpponents.end() || entry->second.disabled) return;
        auto& opponent = entry->second;
        MeleeBody body{&opponent.melee, &opponent.pose, &opponent.health, &actor, &opponent, actor.name, false};
        if (opponent.health == 0) {
            opponent.defeatMs += std::max(0., deltaMs);
            // OG-487: a fight NPC Character::hitByCar killed (NPC::die(false): +236 0x4000; CityRender's other deaths
            // run no Character::die and keep the defeat clip): NPC::Update goes on over the dead NPC, which plays its
            // car-hit clip to -1 (Character::switchAnimation 0x2f6af1's 17..21) and returns at the down test.
            if (opponent.melee.movementFlags & 0x6000u) updateMeleeNpc(*this, opening, terrain, body, elapsed);
            return;
        }
        using Side = CityFightOpponent::Side;
        // OG-487: a car hit's NPC::setHitByCar(true) (+356 0x400) until the 164 get-up's end: NPC::Update returns before
        // its AI part (0x300206), so the down and get-up part runs whichever AI model CityRender gives the NPC (the
        // ranged model below stands in for the AI part only).
        if (opponent.melee.flags356 & 0x400u) {
            updateMeleeNpc(*this, opening, terrain, body, elapsed);
            return;
        }
        if (opponent.scriptedMelee) {
            // AttackAsGood / AttackAsBad's unarmed team member: opcode 46 0x33ac02 (factionsAttack) issued its
            // NPC::attackTarget(NULL) (OG-423: no longer issued here).
            updateMeleeNpc(*this, opening, terrain, body, elapsed);
            return;
        }
        if ((opponent.rangedTarget || opponent.side != Side::neutral) && actor.scriptedRangedWeapon) {
            opponent.pose.walking = false;
            opponent.pose.clipTimeMs += std::max(0., deltaMs);
            const auto& weapon = *actor.scriptedRangedWeapon;
            const Vec3* targetPosition = nullptr;
            int32_t* targetHealth = nullptr;
            auto nearest = std::numeric_limits<float>::max();
            const auto consider = [&](const Vec3& position, int32_t& health) {
                if (health <= 0) return;
                const auto offset = add(position, scale(opponent.pose.position, -1));
                const auto distance = dot(offset, offset);
                if (distance >= nearest) return;
                nearest = distance;
                targetPosition = &position;
                targetHealth = &health;
            };
            if (opponent.rangedTarget) {
                if (*opponent.rangedTarget == "Player") {
                    const auto& position = vehicle && vehicle->occupied ? vehicle->position : player->position;
                    consider(position, playerHealth);
                } else {
                    const auto target = locoOpponents.find(*opponent.rangedTarget);
                    if (target != locoOpponents.end()) consider(target->second.pose.position, target->second.health);
                }
            } else {
                if (opponent.side == Side::hostile) {
                    const auto& position = vehicle && vehicle->occupied ? vehicle->position : player->position;
                    consider(position, playerHealth);
                }
                for (auto& [name, candidate] : locoOpponents)
                    if (!candidate.disabled && candidate.side != Side::neutral && candidate.side != opponent.side)
                        consider(candidate.pose.position, candidate.health);
            }
            opponent.aiming = targetPosition != nullptr;
            if (!targetPosition) return;
            opponent.shotCooldownMs = std::max(0., opponent.shotCooldownMs - deltaMs);
            const auto offset = add(*targetPosition, scale(opponent.pose.position, -1));
            if (offset[0] != 0 || offset[1] != 0)
                opponent.pose.yaw = std::atan2(offset[0], -offset[1]) / radians;
            if (opponent.shotCooldownMs == 0 && nearest <= float(weapon.range) * weapon.range &&
                !crossesWall(terrain, opponent.pose.position, *targetPosition, 28)) {
                if (targetHealth == &playerHealth) damagePlayer(weapon.damage);
                else *targetHealth -= std::min(*targetHealth, weapon.damage);
                opponent.shotCooldownMs = std::max(1, 1000 / weapon.shootFrequency);
            }
            return;
        }
        // ActorAttack 29 0x33b186 (spawnFightOpponent's `attacking`, or an ActorAttack the ranged model above did not
        // take: rangedTarget): NPC::attackTarget(target) at the first update. OG-423: a hit no longer starts an
        // attack (NPC::notifyAttacked raises EvNPC 9, which only an AIManager controller consumes); opcode 46 and a
        // GuardController's state 8 issue theirs at once.
        if ((opponent.attacking || opponent.rangedTarget) && !opponent.melee.attackIssued) {
            meleeAttackTarget(*this, opening, terrain, body,
                              opponent.rangedTarget ? opponent.rangedTarget : std::optional<std::string>("Player"));
            opponent.attacking = true;
            opponent.melee.attackIssued = true;
        }
        // A fight NPC without an attack or a controller keeps its cinematic pose until it has animated.
        if (!opponent.attacking && opponent.melee.lastAnimation == -1 && !fightAiState(actor.name)) {
            opponent.pose.clipTimeMs += std::max(0., deltaMs);
            return;
        }
        updateMeleeNpc(*this, opening, terrain, body, elapsed);
    }();
}

// OG-453: PlayerTest::attack(first) 0x305a1d on the city player (Fists): acquireTarget 0x3035d1 (`acquire`, the
// caller's lock: it returns Character +260 after the acquire), then the melee tail retailPlayerAttackMelee over the
// player's Character (MeleeNpc on the player's body, MeleePlayerAttack): a downed target in reach is kicked, else
// `first` goes to the idle 165 (Character::goToIdle) and Character::punch 0x2f710d runs (retailCharacterPunch, the
// function the fight NPCs run). Character::punch, from 89 or the idle 165 only (a clip in progress or a reaction
// returns 0 with no draw), selects its clip (from the idle: s_fistsCombatSequence[0] 144 and +224 = +228 = 1; from
// 89: [+224], reset to 1 when +224 == +228), then draws lrand48() % 3 (0x2f716c) for the swing sound (0: 145, 1: 146,
// 2: 154; SoundManager::playEx(id, NULL, false, 1.0f, 0, true, 1.0f, NULL), 0x2f71a8 / 0x2f721e / 0x2f72a0), and only
// then tests its target (0x2f71b4: none lands nothing), isTargetInRange(range, cone), the victim and calls
// Character::punched with the selected clip (93 / 94 -> 84, 92 -> 85, 95 -> 86, 144 -> 83) and the damage.
// Deviation (as before OG-453): the press faces its target (the OG-447 stand-in, below). OG-637: PlayerTest::Update's
// lock block orientTowards (0x3056d0) is ported in updatePlayerLock (cityPlayerLockTurn); this stand-in is kept.
// OG-496: with a gun current in the Player's WeaponManager (WeaponManager::getCurrentWeapon 0x3314b9) the gun tail
// retailPlayerAttackArmed (0x305a5a..0x305ae4) runs instead, over the same Character: without +240 0x04000000 and not
// `first`, Character::ready(1.0f) 0x2f26ad; a held lock (`targetLocked`, +0x162) not faced (PlayerTest::isFacingTarget
// 0x3025cd) returns; else PlayerTest::shoot 0x303b6d (Character::shoot 0x2f55d1 over the Player's Weapon: Weapon::isReady
// 0x330a49, the ready / shoot clips, LevelObject::CastRay 0x3179d5 along the target or the front, Weapon::shoot 0x331021
// with its clip decrement, muzzle flash, bullet trace and sound, Character::shooted on a hit, then EvPlayer(22, 2)). A
// gun whose clips the player does not carry (cityPlayerGunCarried; OG-498: the sniper and the projectile) is counted
// (playerUnboundGunAttacks, open item) and the attack is the Fists one.
static int32_t cityPlayerWeaponType(const CityPlayback& playback);
static bool cityPlayerSniperAttack(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain,
                                   bool first); // OG-504
static void cityPlayerAttack(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain, bool first,
                             const std::function<std::optional<std::string>()>& acquire,
                             const std::function<bool()>& targetLocked = {})
{
    // OG-504: the sniper / camera branch comes first (0x305a3e..0x305a4e: no acquireTarget): SniperControlHandler's
    // attack, or COnFootControlHandler's held button with the sniper current outside sniper mode (CameraManager +0x10
    // != 4: no shot).
    if (const auto type = cityPlayerWeaponType(playback); type == 8 || type == 9) {
        cityPlayerSniperAttack(playback, opening, terrain, first);
        return;
    }
    MeleeBody body{&playback.playerCombat, &*playback.player, &playback.playerHealth, &openingPlayer(opening), nullptr,
                   "Player", true};
    MeleeNpc npc(playback, opening, terrain, body);
    MeleeGun weapon(playback, *opening.payphone, body);
    auto* gun = weapon.playerWeapon();
    // OG-496 review: a current gun CityRender's player carries no clips for is counted, and the attack is the Fists
    // one (the pre-OG-496 path), so the player is never left with no attack. OG-498: only the projectile (7: no Rocket)
    // is left (OG-504: the sniper snipes above).
    if (const auto type = cityPlayerWeaponType(playback); type != 0 && !gun) ++playback.playerUnboundGunAttacks[type];
    const auto target = acquire();
    playback.playerCombat.target = target; // Character +260
    if (const auto object = npc.combatTarget()) {
        const auto offset = add(npc.objectPosition(object), scale(playback.player->position, -1));
        if (offset[0] || offset[1]) playback.player->yaw = std::atan2(offset[0], -offset[1]) / radians;
    }
    MeleePlayerAttack attack(npc, targetLocked);
    if (gun) {
        retailPlayerAttackArmed({npc, attack, attack}, first);
        return;
    }
    weapon.withLoaded([&](RetailWeaponState& fists) { // WeaponManager::getCurrentWeapon: Fists (metatype 50)
        return retailPlayerAttackMelee({npc, attack, attack}, fists, first);
    });
}

// ---------------------------------------------------------------- OG-504: sniping
// PlayerTest::attack 0x305a1d's sniper / camera branch (weapon type 8 / 9, before acquireTarget): Weapon::isReady(false)
// 0x330a49, CameraManager +0x10 == 4, then PlayerTest::snipe 0x30577d (8) or PlayerTest::photo 0x303079 (9): the shared
// retailPlayerAttack over the Player's Character (MeleeNpc) and the sniper the Player's WeaponManager holds, bound with
// its Weapon.cpp callees for the call (MeleeGun::withPlayerWeapon: Weapon::snipe's bullet trace and shoot sound,
// Weapon::reload's store and sound). PlayerTest::snipe's rows are MeleePlayerAttack's (CastRay(.., true), the blood
// splash, Character::shooted, getHealth, onObjectKilled, getAmmo / reload, EvPlayer(22, 2)).
static bool cityPlayerSniperAttack(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain,
                                   bool first)
{
    MeleeBody body{&playback.playerCombat, &*playback.player, &playback.playerHealth, &openingPlayer(opening), nullptr,
                   "Player", true};
    MeleeNpc npc(playback, opening, terrain, body);
    if (cityPlayerWeaponType(playback) == 9)
        throw std::logic_error("OG-504: PlayerTest::photo 0x303079 (the camera, weapon type 9): no Item gives it, and "
                               "only scripts 1 / 73's LimitToWeapon(9), which CityRender does not play, make it current "
                               "(VEHICLE.md OG-504).");
    if (!npc.playerGun())
        throw std::logic_error("OG-504: PlayerTest::attack's sniper branch without the sniper's clips on the Player "
                               "(cityPlayerGunCarried).");
    MeleePlayerAttack attack(npc);
    bool shot = false;
    npc.gun.withPlayerWeapon([&](RetailWeaponState& state) {
        attack.weapon = &state;
        shot = retailPlayerAttack({npc, attack, attack}, first);
    });
    if (shot) ++playback.playerSnipes; // PlayerTest::snipe returned 1
    return shot;
}

// The CControlManager side of sniping on the CityRender player (RetailSnipingControls) and the SniperControlHandler
// (RetailSniperControlHandler: the world session's code, attached to its own EventManager here). CControlManager's lock
// word is CityPlayback's (controlLock / controlUnlock / controlsLocked), combatTimestamp and enterCombat are
// AttackControl's (combatMs, combatMode), the on-foot handler is cityPlayerAttackInput (inactive while `active`).
// `bind` sets the call's playback, opening and terrain; the callees outside the playback are its snipingHooks.
struct CitySniperState final : RetailSnipingControls {
    CitySniperState() : handler(*this) {}

    struct Binding {
        CitySniperState& state;
        Binding(CitySniperState& s, CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain)
            : state(s)
        {
            if (state.playback) throw std::logic_error("OG-504: a nested CitySniperState binding.");
            state.playback = &playback;
            state.opening = &opening;
            state.terrain = &terrain;
        }
        ~Binding() { state.playback = nullptr; }
    };

    // ---- RetailSnipingControls
    RetailControlHost& snipingHost() override { return host; }
    RetailEventManager& snipingEvents() override { return events; }
    void lock() override { p().controlLock(); }       // CControlManager::lock 0x32d1bd
    void unlock() override { p().controlUnlock(); }   // CControlManager::unlock 0x32d445
    bool isLocked() const override { return p().controlsLocked(); }
    // CControlManager::enterCombat 0x32d4cd: combatTimestamp = now when it is 5000 ms old; PlayerTest +0x164 = 1.
    void enterCombat() override
    {
        auto& control = p().attackControl;
        const auto now = p().meleeRealTimeMs;
        if (!control.combatMs || now >= *control.combatMs + 5000u) control.combatMs = now;
        control.combatMode = true;
    }
    void setCombatTimestamp(uint32_t now) override { p().attackControl.combatMs = now; }
    bool snipingActive() const override { return active; }
    void switchToSniper() override
    {
        // The on-foot handler's deactivate (COnFootControlHandler::deactivate 0x32e7fd: its four attachments) is
        // cityPlayerAttackInput's gate; the sniper handler attaches to 7, 8, 13 and 0.
        if (!active) ++p().snipingEnters;
        handler.activate();
        active = true;
    }
    void switchToOnFoot() override
    {
        if (active) ++p().snipingExits;
        handler.deactivate();
        active = false;
    }

    CityPlayback& p() const
    {
        if (!playback) throw std::logic_error("OG-504: the CityRender sniping state used outside a binding.");
        return *playback;
    }
    // The callees of the control code outside CControlManager (RetailControlHost) on the CityRender player. The rows
    // the sniping code reaches are bound; the others belong to the on-foot and driving handlers, which CityRender
    // models elsewhere (cityPlayerAttackInput, CityPlayback::drive), and throw naming the original.
    struct Host final : RetailControlHost {
        CitySniperState& s;
        explicit Host(CitySniperState& state) : s(state) {}
        template <class F> static auto need(const F& hook, const char* what)
        {
            if (!hook) throw std::logic_error(std::string("OG-504: unbound sniping hook: ") + what + ".");
            return hook;
        }
        [[noreturn]] static void unbound(const char* what)
        {
            throw std::logic_error(std::string("OG-504: unbound CityRender control host (sniping): ") + what + ".");
        }
        CityPlayback::SnipingHooks& hooks() { return s.p().snipingHooks; }

        bool inCinematic() override { return need(hooks().inCinematic, "ScriptManager::isInCinematic 0x33d04d")(); }
        bool raceStarting() override { unbound("Race::getState (the on-foot handler)"); }
        bool tutorialsEnabled() override { return need(hooks().tutorialsEnabled, "ScriptManager +78")(); }
        void skipCutscene() override { unbound("ScriptManager::skipCutscene (the on-foot handler's locked button)"); }
        uint32_t realTime() override { return s.p().meleeRealTimeMs; }
        bool playerExists() override { return s.p().player.has_value(); }
        uint32_t playerFlags240() override { return s.p().playerCombat.movementFlags; } // MeleeNpc::combatFlags240
        int32_t playerHealth() override { return s.p().playerHealth; }
        // Character::isDown 0x2f1581: +124 is -1 or 162. On the player's clock -1 also stands for PlayerTest's idle 165
        // (updatePlayerReaction); the original's -1 (a clip switchCombatAnimation cleared) is followed in the same
        // PlayerTest::Update by the get-up 164 while alive, and the dead player's exit is the health test before this
        // one. So only 162 is read here.
        bool playerIsDown() override { return s.p().playerCombat.clock.animation == 162; }
        bool playerTargetLocked() override { unbound("PlayerTest +0x162 (the on-foot handler)"); }
        bool playerCombatMode() override { return s.p().attackControl.combatMode; }
        void setPlayerCombatMode(bool value) override { s.p().attackControl.combatMode = value; }
        int32_t playerWeaponType() override { return cityPlayerWeaponType(s.p()); }
        int32_t currentWeaponType() override { return cityPlayerWeaponType(s.p()); }
        RetailControlObject playerVehicle() override { unbound("SavePrimaryInterface::getVehicle (the driving handler)"); }
        void goFromCombatToIdle() override { s.p().playerGoFromCombatToIdle(*s.opening, *s.terrain); }
        void goToCombatIdle() override { s.p().playerGoToCombatIdle(*s.opening, *s.terrain); }
        void startDriving() override { unbound("PlayerTest::startDriving"); }
        void setMovementKey(int32_t, bool) override { unbound("PlayerTest movement keys (the on-foot handler)"); }
        void stopMoving(bool) override { unbound("PlayerTest::stopMoving (the on-foot handler)"); }
        void resumeAttacking() override { unbound("PlayerTest::resumeAttacking (the on-foot handler)"); }
        void move(float, float) override { unbound("PlayerTest::move (the on-foot handler)"); }
        // SniperControlHandler's PlayerTest::attack(false) 0x305a1d (handleAttackPressed / handleAttackHeld).
        void attack(bool first) override { cityPlayerSniperAttack(s.p(), *s.opening, *s.terrain, first); }
        void toggleLock() override { unbound("PlayerTest::toggleLock (the on-foot handler)"); }
        void initDriving(bool) override { unbound("PlayerTest::initDriving"); }
        void switchWeapon(bool) override { unbound("PlayerTest::switchWeapon (the on-foot handler)"); }
        bool hasClosestShop() override { unbound("PlayerTest closestShop (the on-foot handler)"); }
        void triggerClosestShop() override { unbound("Shop::trigger (the on-foot handler)"); }
        void stopDriving(int32_t, bool) override { unbound("PlayerTest::stopDriving"); }
        void exitVehicleToSidewalk(RetailControlObject) override { unbound("the no-door exit (the driving handler)"); }
        void rotatePlayer(float angle) override { s.p().rotatePlayer(*s.opening, angle); }
        void hudWalking() override { need(hooks().hudWalking, "CHudManager::walking 0x323b01")(); }
        void hudDriving() override { unbound("CHudManager::driving (the driving handler)"); }
        void hudSniping() override { need(hooks().hudSniping, "CHudManager::sniping 0x323abd")(); }
        void minimapFollow(RetailControlCameraTarget) override { unbound("MiniMap::setFollowedObject"); }
        void setRadioToggle(bool) override { unbound("ToggleButton (the driving handler)"); }
        bool radioToggleToggled() override { unbound("ToggleButton (the driving handler)"); }
        bool vehicleRadioOn(RetailControlObject) override { unbound("Vehicle +344 (the driving handler)"); }
        void setVehicleRadioOn(RetailControlObject, bool) override { unbound("Vehicle +344 (the driving handler)"); }
        void vehicleAccelerate(RetailControlObject, float) override { unbound("Vehicle::accelerate"); }
        void vehicleBrake(RetailControlObject, float) override { unbound("Vehicle::brake"); }
        void vehicleTurn(RetailControlObject, bool, float) override { unbound("Vehicle::turn"); }
        void vehicleShoot(RetailControlObject) override { unbound("Vehicle::shoot"); }
        void setVehicleControl(RetailControlObject, int32_t, float) override { unbound("Vehicle +984"); }
        bool vehicleExitBlocked(RetailControlObject) override { unbound("Vehicle +510"); }
        bool vehicleCanExit(RetailControlObject, bool) override { unbound("Vehicle::canGoToPoint"); }
        void cameraEnterMode(int32_t mode, RetailControlCameraTarget target, float transition, int32_t flags) override
        {
            if (target != RetailControlCameraTarget::player)
                unbound("CameraManager::enterMode with a target other than PlayerTest::GetPlayer()");
            need(hooks().cameraEnterMode, "CameraManager::enterMode 0x3322bd")(mode, transition, flags);
        }
        void cameraUpdateUpVector(float) override { unbound("CameraManager::updateUpVector (the driving handler)"); }
        void fpsZoom(int32_t fov) override { need(hooks().fpsZoom, "FPSCamera::zoom(int) 0x333f59")(fov); }
        void fpsIncVerticalAngle(float delta) override
        {
            need(hooks().fpsIncVerticalAngle, "FPSCamera::incVerticalAngle 0x333db9")(delta);
        }
        int32_t orientation() override { unbound("GS3DStuff::s_orientation (the driving handler)"); }
        void pauseAllSounds() override { unbound("SoundManager::pauseAll (the on-foot handler's pause button)"); }
        void pushInGameMenu() override { unbound("StateMachine::pushState<GSInGameMenu> (the on-foot handler)"); }
        void playRadio(int32_t) override { unbound("the radio (the driving handler)"); }
        void stopRadio() override { unbound("the radio (the driving handler)"); }
        void nextRadioStation() override { unbound("the radio (the driving handler)"); }
        void setTutorialIds(int32_t text, int32_t title) override
        {
            need(hooks().setTutorialIds, "MenuManager::setTutorialIds 0x2e3e8d")(text, title);
        }
        int32_t menuDepth() override { return need(hooks().menuDepth, "MenuManager::getDepth 0x2e465d")(); }
        void popAllMenus(bool value) override { need(hooks().popAllMenus, "MenuManager::popAll 0x2e6461")(value); }
        void pushMenu(const char* name, bool) override
        {
            if (std::string_view(name) != "Tutorial") unbound("MenuManager::push of a state other than Tutorial");
            need(hooks().pushTutorial, "MenuManager::push(\"Tutorial\", true) 0x2e64bd")();
            ++s.p().sniperTutorials;
        }
        // SniperControlHandler::onKeyboardEvent's development keys ('1'..'4'): CityRender raises no such key event
        // (CityPlayback::SniperInput's keys are Q, E, W, A, S, D and the arrows).
        void debugKey(RetailControlHandlerKind, int32_t key, bool) override
        {
            throw std::logic_error("OG-504: SniperControlHandler development key " + std::to_string(key) +
                                   " reached the CityRender player.");
        }
    };

    CityPlayback* playback = nullptr;
    const CityOpening* opening = nullptr;
    const CityTerrain* terrain = nullptr;
    RetailEventManager events;  // the SniperControlHandler's EventManager (Application +0x38's sniping part)
    RetailSniperControlHandler handler;
    Host host{*this};
    bool active = false;        // CControlManager +0 == +0xc
};

namespace {
CitySniperState& citySniper(CityPlayback& playback)
{
    if (!playback.sniper) playback.sniper = std::make_shared<CitySniperState>();
    return *playback.sniper;
}
} // namespace

bool CityPlayback::sniperHandlerActive() const { return sniper && sniper->active; }

int32_t CityPlayback::sniperFov() const { return sniper ? sniper->handler.fov : 50; }

// COnFootControlHandler::onEvent 0x32ed5d's attack press with WeaponManager::getCurrentWeapon's type 8 or 9
// (0x32eef8..): CControlManager::lock 0x32d1bd, then CControlManager::enterSniping(true) 0x32d299 (the shared
// RetailSnipingControls::enterSniping: CHudManager::sniping, Character::goToCombatIdle (64), CameraManager::enterMode(4,
// player, 0.3, 0), the switch to the SniperControlHandler, the sniper tutorial). FPSCamera::enter unlocks at the end of
// the 0.3 s transition.
static void cityPlayerEnterSniping(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain)
{
    auto& sniper = citySniper(playback);
    CitySniperState::Binding binding(sniper, playback, opening, terrain);
    sniper.lock();
    sniper.enterSniping(true);
}

void CityPlayback::stepSniping(const CityOpening& opening, const CityTerrain& terrain, const SniperInput& input)
{
    if (!sniperHandlerActive()) throw std::logic_error("OG-504: CityPlayback::stepSniping without the SniperControlHandler.");
    auto& state = *sniper;
    CitySniperState::Binding binding(state, *this, opening, terrain);
    // The frame's events in the event pump's order: the keyboard (EvKeyboard presses: Application::OnEvent), then the
    // HUD's VirtualButtons (CHudManager::update: +0x78 before +0x7c, regUpdatableComponents order).
    for (const auto key : input.keys) state.events.raise(RetailKeyboardEvent(uint32_t(key), key, true));
    for (int i = 0; i < input.exitSightReleases; ++i)
        state.events.raise(RetailVirtualButtonEvent(RetailVirtualButtonEvent::released, RetailButtonType::exitSight));
    if (input.attackPressed)
        state.events.raise(RetailVirtualButtonEvent(RetailVirtualButtonEvent::pressed, RetailButtonType::attack));
    else if (input.attackHeld)
        state.events.raise(RetailVirtualButtonEvent(RetailVirtualButtonEvent::held, RetailButtonType::attack));
    if (input.attackReleased)
        state.events.raise(RetailVirtualButtonEvent(RetailVirtualButtonEvent::released, RetailButtonType::attack));
    // CControlManager::update 0x32d72d (PlayerTest::Update): returns at once in a cinematic; else the sniper exit.
    if (!controlUpdateSkipped) state.updateSniping();
}

// FPSCamera::enter 0x333f71 (CameraManager::updateTransition's currentEnter at the end of enterMode(4)'s transition):
// CHudManager::sniping, PlayerTest::_SetTarget(NULL, false), PlayerTest::hideMesh 0x300d85 (+0xf0 |= 0x800, the scene
// node's setVisible(false): the Player and its gun are not drawn, citySurfaceVisible / poseCityActors), then
// CControlManager::unlock.
void CityPlayback::fpsEnter(const CityOpening& opening, const CityTerrain& terrain, bool payphoneTargetLocked)
{
    if (!snipingHooks.hudSniping) throw std::logic_error("OG-504: FPSCamera::enter's CHudManager::sniping is unbound.");
    snipingHooks.hudSniping();
    // _SetTarget(NULL, false) (0x333f9a): OG-605 the old target's notify, then PlayerTest +0x108.
    clearPlayerTarget(opening, terrain, payphoneTargetLocked);
    if (!snipingHooks.clearPlayerTarget)
        throw std::logic_error("OG-504: FPSCamera::enter's PlayerTest::_SetTarget(NULL, false) is unbound.");
    snipingHooks.clearPlayerTarget();
    playerTestHideMesh(true); // PlayerTest::hideMesh 0x333fa6
    controlUnlock();
    ++fpsEnters;
}

// FPSCamera::exit 0x3340c1 (CameraManager::enterMode's currentExit): CControlManager::exitSniping(false), then
// PlayerTest::showMesh 0x301595 (+0xf0 &= ~0x800, setVisible(true)); CameraManager::setFOV(50) is the camera's.
void CityPlayback::fpsExit(const CityOpening& opening, const CityTerrain& terrain)
{
    if (sniper) {
        auto& state = *sniper;
        if (state.playback) {
            state.exitSniping(false); // reached from the bound exitSniping(true)'s CameraManager::enterMode
        } else {
            CitySniperState::Binding binding(state, *this, opening, terrain);
            state.exitSniping(false);
        }
    }
    playerTestHideMesh(false); // PlayerTest::showMesh 0x3340de
    ++fpsExits;
}

void CityPlayback::playerTestHideMesh(bool hidden)
{
    // 0x300d86..0x300d90 / 0x301596..0x3015a0: the +0xf0 store comes first, then the scene node's setVisible (vt+0x50).
    if (hidden) playerCombat.movementFlags |= 0x800u;
    else playerCombat.movementFlags &= ~0x800u;
    if (!cityOg639LegacyNoMeshBit() && playerTestMeshStore) playerTestMeshStore(hidden);
}

// FPSCamera::scroll 0x333e41 / SniperControlHandler A / D: PlayerTest::SetRotation(GetRotation() * quaternion().set(0, 0,
// angle)). The angle is a scene rotation about Z like an authored one: a positive angle turns the front (-sin t, -cos t)
// to the player's right, so the pose yaw takes it through authoredPoseYaw (OG-659; it was added as it is, which turned
// D and a drag the wrong way).
void CityPlayback::rotatePlayer(const CityOpening&, float angleRadians)
{
    if (!player) throw std::logic_error("OG-504: PlayerTest::SetRotation without the Player (PlayerTest::GetPlayer NULL).");
    player->yaw += authoredPoseYaw(angleRadians / radians);
}


// OG-453: the on-foot attack button with Fists, COnFootControlHandler / CControlManager (CityPlayback::AttackControl):
// * a release, handleAttackReleased 0x32e69d: unknown44 && unknown28[3] == 1 clears both; unknown28[2] = now;
// * a press, handleAttackPressed 0x32e76d: +240 & 0x10000000 (a punch or kick in progress) && !unknown44 sets
//   unknown28[3] = 1 (the buffered press); handleStickReleased(true) stops the player and clears unknown13; then
//   PlayerTest::attack(!unknown45 || unknown13) = attack(!unknown45);
// * then CControlManager::update 0x32d72d from PlayerTest::Update (0x304fc2): unknown45 = now <= unknown28[2] + 500;
//   it returns while +240 has 0x10000000; with unknown28[3] it raises EvVirtualButton(Released, 0) when unknown44 is
//   set, else sets unknown44 and raises EvVirtualButton(Pressed, 0) (the two handlers above, synchronously).
// OG-457, the rest of the original's attack button and its update:
// * the press and release also stamp CControlManager +0x18 combatTimestamp (0x32e7ae, 0x32e6ba); the press clears
//   COnFootControlHandler unknown12 (0x32e7cc, the stick enable) and ends in CControlManager::enterCombat 0x32d4cc
//   (combatTimestamp = now when it is 5000 ms old, which the press's own stamp never is; PlayerTest +0x164
//   combatMode = 1);
// * a stick move with unknown12 set, handleStickMove 0x32e615: PlayerTest::move, unknown13 = 1 (which the next
//   press's handleStickReleased(true) clears again) and resetStickState, unknown28[2] = 0 (0x32e63c): a 0 against the
//   device's real time, so the 500 ms window closes (releaseMs unset);
// * during a CControlManager lock (controlsLocked) COnFootControlHandler::onEvent 0x32ed5d returns: the stick move,
//   the press, the release and the update's own Pressed / Released raises reach no handler (the update still sets
//   unknown44 before its Pressed raise). The player's punched reactions are no lock;
// OG-461:
// * the stick's release with unknown12 set, handleStickReleased(false) 0x32e5ed: PlayerTest::stopMoving, then in
//   combat (PlayerTest +0x164) PlayerTest::resumeAttacking 0x3015b9 (retailPlayerResumeAttacking), unknown13 = 0. The
//   press's handleStickReleased(true) runs the same resumeAttacking before PlayerTest::attack;
// * the car door action's end is CControlManager::unlock (PlayerTest::updateCarInteraction 0x304288,
//   finishedStopDriving 0x301e9a): OG-465: drive()'s endDoorAction, its start's lock is beginDoorAction;
// * CControlManager::update, before its Fists part: !targetLocked (PlayerTest +0x162) && combatMode && now >=
//   combatTimestamp + 5000 (0x32d778..0x32d794) -> exitCombat 0x32d1ec (combatMode = 0) and
//   Character::goFromCombatToIdle 0x2f27c9 (0x32d79e); with no punch clip and no buffered press it sets unknown12
//   (0x32d856); CControlManager::unlock 0x32d445 sets unknown12 too.
// `attack(first, buffered)`: buffered is the update's own Pressed raise. `targetLocked` is read at the update, after
// the press's acquireTarget.
// OG-496: with a gun current (WeaponManager::getCurrentWeapon's type != 0: cityPlayerWeaponType) the handlers take
// their gun branches:
// * a release, handleAttackReleased 0x32e69d: +0x10 = 0, combatTimestamp = now, +0x1c = combatTimestamp (0x32e6e2);
// * a press, handleAttackPressed 0x32e76d: +0x10 = 1, +0x1c = 0, +0x2e = 0, +0x20 = the old combatTimestamp
//   (0x32e78e..0x32e79a), then as with Fists: combatTimestamp = now, handleStickReleased(true),
//   PlayerTest::attack(!unknown45), unknown12 = 0, enterCombat (no buffered press);
// * the button held (VirtualButton's EvVirtualButton Held on every touched frame after the first: the attack button down
//   this frame without a press, CityPlayback::attackButtonDown), handleAttackHeld 0x32e6f9: +0x10 = 2, then (gun only)
//   combatTimestamp = now, +0x2e = 1 once now >= +0x20 + 500, and with unknown12 set handleStickReleased(true),
//   unknown12 = 0, PlayerTest::attack(true), else PlayerTest::attack(false);
// * CControlManager::update 0x32d72d's gun part (after the 5000 ms exit; unknown45 is not updated): +0x1c set and
//   (now >= +0x1c + 250 or +0x2e) sets unknown12 and zeroes +0x1c (0x32d836..0x32d844).
static int32_t cityPlayerWeaponType(const CityPlayback& playback)
{
    auto* manager = playback.playerArmory ? playback.playerArmory->weaponManager() : nullptr;
    auto* weapon = manager ? manager->getCurrentWeapon() : nullptr;
    return weapon ? weapon->weaponType() : 0;
}
// OG-496 review: the handlers' gun branches need a gun the Player attacks with (cityPlayerGunCarried); with any other
// gun current the attack is the Fists one (cityPlayerAttack), so the Fists branches run.
static bool cityPlayerCarriedGun(const CityPlayback& playback, const CityOpening& opening)
{
    auto* manager = playback.playerArmory ? playback.playerArmory->weaponManager() : nullptr;
    auto* weapon = manager ? manager->getCurrentWeapon() : nullptr;
    return weapon && weapon->weaponType() != 0 && cityPlayerGunCarried(openingPlayer(opening), *weapon);
}

// OG-504: an attack press with WeaponManager::getCurrentWeapon's type 8 or 9 is not handleAttackPressed: onEvent 0x32ed5d
// locks the CControlManager and enters sniper mode (cityPlayerEnterSniping); from then on the SniperControlHandler is the
// active handler and CControlManager::update returns after its sniper part (0x32d76e..0x32d776), so the rest of this
// update does not run (CityPlayback::stepSniping takes the frames).
static void cityPlayerAttackInput(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain,
                                  bool pressed, bool released, bool stickMoved, bool stickReleased,
                                  const std::function<bool()>& targetLocked, const std::function<void(bool, bool)>& attack,
                                  const std::function<void()>& combatToIdle)
{
    auto& control = playback.attackControl;
    const auto now = playback.meleeRealTimeMs;
    const bool locked = playback.controlsLocked();
    const bool gun = cityPlayerCarriedGun(playback, opening);
    // handleStickReleased 0x32e5ed: PlayerTest::stopMoving(fast), resumeAttacking in combat (0x32e604), unknown13 = 0.
    const auto stickRelease = [&](bool fast) {
        playback.playerStopMoving(opening, fast); // OG-622: the pose's walk alone before
        if (control.combatMode) retailPlayerResumeAttacking(playback.playerResumeAttack, playback.playerCombat.movementFlags);
    };
    const auto release = [&] {
        control.handlerState = 0;
        control.combatMs = now;
        if (gun) {
            control.gunReleaseMs = now;
            return;
        }
        if (control.autoPressed && control.buffered) control.autoPressed = control.buffered = false;
        control.releaseMs = now;
    };
    const auto press = [&](bool buffered) {
        control.handlerState = 1;
        if (gun) {
            control.gunReleaseMs.reset();
            control.heldLong = false;
            control.previousCombatMs = control.combatMs;
        } else if ((playback.playerCombat.movementFlags & 0x10000000u) && !control.autoPressed) {
            control.buffered = true;
        }
        control.combatMs = now;
        stickRelease(true); // handleStickReleased(true)
        attack(!control.combo, buffered);
        control.stickEnabled = false;
        control.combatMode = true; // CControlManager::enterCombat
    };
    const auto held = [&] {
        control.handlerState = 2;
        if (!gun) return;
        control.combatMs = now;
        if (now >= control.previousCombatMs.value_or(0) + 500u) control.heldLong = true;
        if (control.stickEnabled) {
            stickRelease(true); // handleStickReleased(true)
            control.stickEnabled = false;
            attack(true, false);
        } else {
            attack(false, false);
        }
    };
    if (!locked) {
        if (stickMoved && control.stickEnabled) control.releaseMs.reset();
        if (stickReleased && control.stickEnabled) stickRelease(false); // EvStickReleased: handleStickReleased(false)
        if (released) release();
        if (const auto type = cityPlayerWeaponType(playback); pressed && (type == 8 || type == 9))
            cityPlayerEnterSniping(playback, opening, terrain); // OG-504
        else if (pressed) press(false);
        else if (playback.attackButtonDown) held();
    }
    // OG-480 review: CControlManager::update 0x32d72d returns at 0x32d742 in a cinematic (controlUpdateSkipped).
    if (playback.controlUpdateSkipped) return;
    // OG-504: the sniper exit test, then the return with the SniperControlHandler active.
    if (playback.sniperHandlerActive()) {
        auto& sniper = *playback.sniper;
        CitySniperState::Binding binding(sniper, playback, opening, terrain);
        sniper.updateSniping();
        return;
    }
    if (control.combatMode && (!control.combatMs || now >= *control.combatMs + 5000u) && !targetLocked()) {
        control.combatMode = false;
        combatToIdle();
    }
    if (gun) {
        if (control.gunReleaseMs && (now >= *control.gunReleaseMs + 250u || control.heldLong)) {
            control.stickEnabled = true;
            control.gunReleaseMs.reset();
        }
        return;
    }
    control.combo = control.releaseMs && now <= *control.releaseMs + 500u;
    if (playback.playerCombat.movementFlags & 0x10000000u) return;
    if (!control.buffered) {
        control.stickEnabled = true;
        return;
    }
    if (control.autoPressed) {
        if (!locked) release();
        return;
    }
    control.autoPressed = true;
    if (!locked) press(true);
}

// OG-496: PlayerTest::Update 0x304ec9's Character::checkForWeaponReload 0x2f207d (0x30510a, on foot, after
// CControlManager::update): with the Player's current gun empty (Weapon::getClip <= 0) and its ammunition type held
// (WeaponManager::getAmmo > 0: PlayerTest is category 8), Weapon::reload(false, ammo) 0x330bf9 (the WeaponManager's
// store, Weapon::playReloadSound) and the reload clip (setReloadAnimation: type 1 / 5 -> 51, looped).
static void cityPlayerCheckWeaponReload(CityPlayback& playback, const CityOpening& opening, const CityTerrain& terrain)
{
    // OG-504: Character::checkForWeaponReload (0x30510a) is on the on-foot branch only: not with PlayerTest +0xf0 0x800
    // (FPSCamera::enter's hideMesh while sniping; the sniper's empty clip reloads at the next snipe, PlayerTest::snipe's
    // Weapon::reload).
    // OG-631: nor driving (the same bit); a dead player on foot still reloads (0x30505e goes on to 0x304f84).
    if (!playback.playerTestOnFootPath(opening)) return;
    MeleeBody body{&playback.playerCombat, &*playback.player, &playback.playerHealth, &openingPlayer(opening), nullptr,
                   "Player", true};
    MeleeNpc npc(playback, opening, terrain, body);
    if (!npc.playerGun()) return; // Fists: getWeaponType 0 returns (0x2f2090); a gun not carried never fires
    struct Host final : RetailCharacterReloadHost {
        MeleeNpc& npc;
        RetailWeapon* weapon = nullptr;
        explicit Host(MeleeNpc& n) : npc(n) {}
        RetailWeapon* getWeapon() override { return weapon; }
        std::int32_t levelCategory() override { return 8; } // PlayerTest (s_type 8)
        std::int32_t npcCategory428() override { meleeUnported("NPC +428 of the Player (setReloadAnimation)"); }
        void setAnimation(const RetailAnimationRequest& request) override
        {
            npc.combatSetAnimation(request.animation, request.speed, request.loop, request.rootMotion,
                                   request.directionalMotion);
        }
    } host{npc};
    auto& ammo = playback.playerArmory->weaponManager()->ammunitionStore();
    npc.gun.withPlayerWeapon([&](RetailWeaponState& state) {
        host.weapon = &state.weapon();
        const auto before = state.clip();
        checkRetailCharacterWeaponReload(host, ammo, state);
        if (before <= 0 && state.clip() > 0) ++playback.playerReloads;
    });
}

bool CityPlayback::playerTestOnFootPath(const CityOpening& opening) const
{
    return opening.payphone && player && !playerTestMeshHidden();
}

bool CityPlayback::playerTestMeshHidden() const
{
    // FPSCamera::enter's hideMesh (sniping); OG-639: also startDriving's (the Character clock's copy of the word).
    if (playerMeshHidden()) return true;
    // OG-636: the driving half: +0xf0 0x400, set right after startDriving's hideMesh and cleared right after stopDriving's
    // showMesh. The occupancy (the legacy toggle, or no native PlayerTest bound) is set from case 1's door clip
    // (beginPlayerCarEntry) to the end of the exit clip, so it also covers the entry before case 5 and the exit after
    // stopDriving, which the original runs on the on-foot path.
    // OG-639: the hook reads the stored bit itself (the native PlayerTest's RetailPlayer::flags240 & 0x800), not the 0x400
    // stand-in (kept under OPENGANGSTAR_OG639_LEGACY_NO_MESH_BIT=1, the binding's choice).
    if (cityOg636LegacyHiddenMeshFeed() || !playerTestSeatFlag) return vehicle && vehicle->occupied;
    return playerTestSeatFlag();
}

// OG-504: the on-foot weapon reload as its own call (the sniping frames' PlayerTest::Update before FPSCamera::enter).
// OG-631: CityRender's every on-foot pass (stepFrameVehicles), right before the lock block.
void CityPlayback::checkPlayerWeaponReload(const CityOpening& opening, const CityTerrain& terrain)
{
    // OG-630 / OG-631: 0x30510a precedes the lock block 0x3051f0 once per PlayerTest::Update.
    if (weaponReloadBeforeLock) {
        if (weaponReloadMarked)
            throw std::logic_error("OG-631: a second weapon reload (0x30510a) before PlayerTest::Update's lock block.");
        weaponReloadMarked = true;
    }
    cityPlayerCheckWeaponReload(*this, opening, terrain);
}

// OG-633: the door feed's move-to part (the move-to block 0x3052c8, the +372 dispatch 0x305354) follows the lock block
// 0x3051f0..0x30523a once per PlayerTest::Update (doorFeedAfterLock).
void CityPlayback::requirePlayerLockBeforeDoorFeed()
{
    if (!doorFeedAfterLock) return;
    if (!playerLockMarked)
        throw std::logic_error("OG-633: PlayerTest::Update's move-to block (0x3052c8) with no lock block (0x3051f0) before it.");
    playerLockMarked = false;
}

// OG-461: PlayerTest::attack 0x305a1d's acquireTarget 0x3035d1 with no target (Character +260): the first fight
// Character getAttackableTarget 0x303315 returns becomes the lock (_SetTarget(target, true): Character::goToCombatIdle
// at 0x3012c4), the city Loco fights' lock (locoLockTarget).
static std::optional<std::string> cityAcquireLocoTarget(CityPlayback& playback, const CityOpening& opening,
                                                        const CityTerrain& terrain)
{
    if (!playback.locoLockTarget)
        if (const auto name = playback.playerAttackableTarget(opening, terrain);
            name && playback.locoOpponents.count(*name)) {
            playback.locoLockTarget = *name;
            playback.playerGoToCombatIdle(opening, terrain);
        }
    return playback.locoLockTarget;
}

// OG-447: the lock block's last test (0x305248..0x3052c6): the direction from the player to the target, normalised,
// with |dot(normal, (0, 0, 1))| > cosf(0.2617994f) (more than 75 degrees off the horizontal) lets the target go.
static bool cityLockTargetNearVertical(const CityPlayerPose& player, const std::array<float, 3>& target)
{
    const auto normal = retailSceneNormalizeVector(add(target, scale(player.position, -1)));
    return std::fabs(normal[2]) > std::cos(0.2617994f);
}

// OG-637: the lock block's turn (0x30568a..0x3056d8), reached for a held target that is neither dead (vt+0x54,
// 0x305204) nor hidden (its scene node +0x10 non-NULL and visible, vt+0x48 at 0x30521a): with PlayerTest +0xf0 & 0xfe
// clear (0x30568a..0x305692; set, `b 0x30523e` with no call), PlayerTest::orientTowards 0x3056d0 of GetPosition (the
// player's Character +4, vt+0x30, 0x305696) - the target's GetPosition (vt+0x30, 0x3056a0): x, y, z by one fsub each
// (0x3056ae / 0x3056b8 / 0x3056c2), at this pass's +336. orientPlayerTowards is the one turn body (OG-625:
// retailPlayerOrientTurn; the yaw, then facing = GetFront). Its result is stored to +0x163 (0x3056d6), which no code
// reads (build/reviews/OG-637/arm/literal_0x163_users.txt): counted only. Then `b 0x30523e` (the near-vertical test).
// No turn: the legacy orders (no CityPlayerLockTurn).
static void cityPlayerLockTurn(CityPlayback& playback, const std::array<float, 3>& target,
                               const std::optional<CityPlayerLockTurn>& turn)
{
    if (!turn || (turn->flags240 & 0xfeu)) return;
    if (!playback.player) throw std::logic_error("OG-637: the lock block's orientTowards without the player pose.");
    const auto& position = playback.player->position;
    const std::array<float, 3> direction{position[0] - target[0], position[1] - target[1], position[2] - target[2]};
    const bool aligned = playback.orientPlayerTowards(direction, turn->unknown336);
    ++playback.playerLockTurns;
    if (aligned) ++playback.playerLockTurnsAligned;
}

// OG-447: PlayerTest::Update 0x304ec9's lock block (targetLocked && target) over the fight Character lock
// (locoLockTarget); returns the target kept (end: none or let go). updatePlayerLock runs it and stores the lock.
// OG-637: `turn` as for updatePlayerLock.
std::map<std::string, CityFightOpponent, std::less<>>::iterator CityPlayback::updateLocoLock(
    const CityOpening& opening, const std::optional<CityPlayerLockTurn>& turn)
{
    auto target = locoLockTarget ? locoOpponents.find(*locoLockTarget) : locoOpponents.end();
    // OG-447: PlayerTest::Update 0x304ec9's lock block (targetLocked && target): a dead target (vt+0x54) is let go
    // (onObjectKilled, then _SetTarget(0, ...)); so is one whose scene node is hidden (a disabled Character:
    // LevelObject::disable's setVisible(false)); else, when the direction to it, normalised, has
    // |dot(normal, (0, 0, 1))| > cosf(0.2617994f) (more than 75 degrees off the horizontal), _SetTarget(0, true).
    if (target != locoOpponents.end()) {
        const auto& locked = target->second;
        // OG-499: a dead target first gets PlayerTest::onObjectKilled 0x304c05 (0x3056fc..0x305700, then the release at
        // 0x305224): its NPC branch (retailPlayerOnKilledNpc: the kill line for +428 0..3, then EvPlayer(22) 0 / 7 / 1
        // by +4 bit 7 and +428, the WantedLevelManager's crime / assault events) for a kill by the gun or the fists.
        if (locked.health <= 0) {
            const auto* actor = meleeActorNamed(opening, target->first);
            if (!actor || !actor->npcRecord)
                throw std::logic_error("OG-499: PlayerTest::onObjectKilled of the fight NPC " + target->first +
                                       " without its NPC record.");
            cityPlayerOnNpcKilled(*this, actor->npcRecord->fields[0], locked.melee.flags4);
            ++playerLockKills;
        }
        // OG-637: alive and shown, the turn (0x30568a), before the near-vertical test (0x30523e).
        if (locked.health > 0 && !locked.disabled) cityPlayerLockTurn(*this, locked.pose.position, turn);
        const bool keep = !locked.disabled && locked.health > 0 && !cityLockTargetNearVertical(*player, locked.pose.position);
        if (!keep) target = locoOpponents.end();
    }
    return target;
}

// OG-507: PlayerTest::Update 0x304ec9's lock block 0x3051f0..0x305224 over the player's one target (PlayerTest +0x108,
// read by _GetTarget: the fight Character lock, else the payphone attacker's lock), once per frame on foot whatever the
// attack path. On foot PlayerTest::Update runs Character::checkForWeaponReload (0x30510a), the lock block, updateAnim
// (0x30539a), then CControlManager::update (0x30541e -> 0x304fc2); the attack and lock presses reach PlayerTest from the
// event pump before the states update (and before the list-0 walk's NPC::Update). CityRender runs the presses after
// the walk (in the attack path), so its frame calls this between the walk and the attack path: the same cyclic order
// (walk, lock block, presses). The driving path (Character +0xec & 0x800, 0x304f92) skips the block, as an occupied
// car does here; the player's death bits do not (0x30501e / 0x30505e both go on to 0x304f84).
void CityPlayback::updatePlayerLock(const CityOpening& opening, bool& payphoneTargetLocked,
                                    const CityCinematicPlacement* payphoneLock,
                                    const std::optional<CityPlayerLockTurn>& turn)
{
    // OG-630 / OG-631: on the on-foot path (0x305104) Character::checkForWeaponReload 0x30510a precedes this block
    // (0x3051f0).
    if (weaponReloadBeforeLock) {
        if (!weaponReloadMarked)
            throw std::logic_error("OG-631: PlayerTest::Update's lock block with no weapon reload (0x30510a) before it.");
        weaponReloadMarked = false;
    }
    // OG-633: and this block precedes the move-to block 0x3052c8 and the +372 dispatch 0x305354 (the door feed's
    // move-to part, requirePlayerLockBeforeDoorFeed).
    if (doorFeedAfterLock) {
        if (playerLockMarked)
            throw std::logic_error("OG-633: a second lock block (0x3051f0) before PlayerTest::Update's move-to block.");
        playerLockMarked = true;
    }
    // OG-504: the hidden-mesh branch (0x304f92) is also the sniping one (FPSCamera::enter's hideMesh).
    if (!playerTestOnFootPath(opening)) return;
    if (locoLockTarget) {
        const auto target = updateLocoLock(opening, turn);
        locoLockTarget = target != locoOpponents.end() ? std::optional{target->first} : std::nullopt;
    }
    // Lock +4 follows +0x108 again once the lock that Character::die cleared it for is gone (a dead target never stays).
    if (lockTargetDied != locoLockTarget) lockTargetDied.reset();
    if (locoLockTarget) return;
    if (!payphoneTargetLocked) return;
    // The payphone attacker as +0x108. Once ActorAttack (29) made its body, it is a Character: dead (vt+0x54, health
    // <= 0 as for the fight Characters) gets PlayerTest::onObjectKilled 0x304c05 (0x305700) with its NPC +428 and +4,
    // then the release; hidden (LevelObject::disable: payphoneOpponentDisabled) or near-vertical is let go. Before
    // ActorAttack it is WaitForLock's placement (the NPC standing in the cinematic): hidden (not visible) or
    // near-vertical is let go. With neither the NPC has left the world (its scene node hidden): let go.
    bool keep = false;
    if (payphonePursuer && payphoneAttack) {
        if (payphoneOpponentHealth <= 0) {
            const auto* actor = meleeActorNamed(opening, payphoneAttack->attacker);
            if (!actor || !actor->npcRecord)
                throw std::logic_error("OG-507: PlayerTest::onObjectKilled of the payphone attacker " +
                                       payphoneAttack->attacker + " without its NPC record.");
            cityPlayerOnNpcKilled(*this, actor->npcRecord->fields[0], payphoneMelee.flags4);
            ++playerLockKills;
        }
        // OG-637: alive and shown, the turn (0x30568a), before the near-vertical test (0x30523e).
        if (payphoneOpponentHealth > 0 && !payphoneOpponentDisabled)
            cityPlayerLockTurn(*this, payphonePursuer->position, turn);
        keep = !payphoneOpponentDisabled && payphoneOpponentHealth > 0 &&
               !cityLockTargetNearVertical(*player, payphonePursuer->position);
    } else if (payphoneLock) {
        // OG-637: WaitForLock's NPC is no Character here (alive: vt+0x54 false); shown, it gets the turn too.
        if (payphoneLock->visible && !payphoneOpponentDisabled) cityPlayerLockTurn(*this, payphoneLock->position, turn);
        keep = payphoneLock->visible && !payphoneOpponentDisabled &&
               !cityLockTargetNearVertical(*player, payphoneLock->position);
    }
    // _SetTarget(0, !isInCinematic) (0x305224..0x30523a): the camera follows through cityCameraTrackTarget.
    if (!keep) payphoneTargetLocked = false;
}

void CityPlayback::punchPayphoneOpponent(const CityOpening& opening, const CityTerrain& terrain,
                                         double, bool pressed, bool locked, bool released, bool stickMoved,
                                         const std::function<bool()>& acquireLock, bool stickReleased)
{
    if (!opening.payphone || !player || playerHealth == 0 || (vehicle && vehicle->occupied)) return;
    // OG-461: COnFootControlHandler::onEvent 0x32ed5d routes the attack button with or without a payphone attacker
    // (OG-457 routed it only with one). With none, PlayerTest::attack's acquireTarget walks the list-0 Characters
    // (the fight Characters; before ActorAttack the payphone attacker is no Character here) and the punch swings, draws
    // and plays its sound with no target (0x2f71b4).
    bool lock = locked;
    const auto targetLocked = [&] { return lock || (locoLockTarget && locoOpponents.count(*locoLockTarget)); };
    cityPlayerAttackInput(*this, opening, terrain, pressed, released, stickMoved, stickReleased, targetLocked,
                          [&](bool first, bool buffered) {
        // OG-457: the update's buffered press is one more PlayerTest::attack, whose acquireTarget 0x3035d1 runs again
        // with no lock (the caller took the lock for the presses it saw: acquirePayphoneLock).
        if (buffered && !lock && acquireLock) lock = acquireLock();
        cityPlayerAttack(*this, opening, terrain, first, [&]() -> std::optional<std::string> {
            if (lock && payphoneAttack && payphonePursuer) return payphoneAttack->attacker;
            if (lock) return std::nullopt; // the lock WaitForLock waits on, before ActorAttack (no Character)
            // getAttackableTarget over no Character (no fight Character, no payphone attacker) returns none.
            if (locoOpponents.empty()) return std::nullopt;
            return cityAcquireLocoTarget(*this, opening, terrain);
        }, targetLocked);
    }, [&] { playerGoFromCombatToIdle(opening, terrain); });
    // OG-496: the reload. OG-631: PlayerTest::Update runs it (0x30510a) before the lock block, which CityRender does
    // (weaponReloadBeforeLock); only OPENGANGSTAR_OG631_LEGACY_ONFOOT_RELOAD=1 (or a playback no CityRender drives) runs
    // it here, after the attack.
    if (!weaponReloadBeforeLock) cityPlayerCheckWeaponReload(*this, opening, terrain);
}

void CityPlayback::punchLocoOpponent(const CityOpening& opening, const CityTerrain& terrain,
                                    double, bool pressed, bool lockPressed, bool released, bool stickMoved,
                                    bool stickReleased)
{
    if (!opening.payphone || !player || playerHealth == 0 || (vehicle && vehicle->occupied)) {
        locoLockTarget.reset();
        return;
    }
    // OG-507: PlayerTest::Update's lock block is not run here: the frame runs updatePlayerLock once, before the attack
    // path (whichever it is).
    // The lock button: PlayerTest::toggleLock 0x301359. Locked: _SetTarget(0, true). Not locked: lockRequested
    // (+0x161) ^= 1 and +0x163 = 0, and +0x161 is read by no function (only _SetTarget, toggleLock, acquireTarget and
    // the ctor store it), so the button never takes a target.
    // OG-457: COnFootControlHandler::handleLockPressed 0x32e59d first zeroes combatTimestamp when a target is held
    // (resetCombatTimestamp, 0x32e5b2): the 5000 ms combat exit then comes at the next update.
    // OG-461: during a CControlManager lock onEvent 0x32ed5d drops the lock button too.
    // PlayerTest +0x108 names an object: a name that is no fight Character is no lock (as updateLocoLock's find).
    if (locoLockTarget && !locoOpponents.count(*locoLockTarget)) locoLockTarget.reset();
    if (lockPressed && !controlsLocked() && locoLockTarget) {
        locoLockTarget.reset();
        attackControl.combatMs.reset();
    }
    // The attack button: PlayerTest::attack 0x305a1d calls acquireTarget 0x3035d1 before the melee tail: with no
    // target (Character +260), getAttackableTarget(this + 4, WeaponManager::getCurrentWeapon(), NULL) becomes the lock
    // (_SetTarget(target, true): Character::goToCombatIdle at 0x3012c4; lockRequested = 1). OG-451 / OG-453: with no
    // lock the punch still swings (its clip, lrand48 draw and swing sound) and lands on nothing (0x2f71b4).
    const auto targetLocked = [&] { return locoLockTarget.has_value(); };
    cityPlayerAttackInput(*this, opening, terrain, pressed, released, stickMoved, stickReleased, targetLocked, [&](bool first, bool) {
        cityPlayerAttack(*this, opening, terrain, first, [&] { return cityAcquireLocoTarget(*this, opening, terrain); },
                         targetLocked);
    }, [&] { playerGoFromCombatToIdle(opening, terrain); });
    // OG-496: the reload; OG-631: as in punchPayphoneOpponent, here only without weaponReloadBeforeLock.
    if (!weaponReloadBeforeLock) cityPlayerCheckWeaponReload(*this, opening, terrain);
    // OG-423: no once-hit trigger: the victim's NPC::notifyAttacked (meleeNotifyAttacked) raised EvNPC 9.
}

// OG-447 / OG-449: the list-0 objects PlayerTest::getAttackableTarget 0x303315 and CameraManager::getClickedTarget
// 0x332cf5 walk, in list order (CityLockObject): the enabled fight Characters (locoOpponents in name order), then the
// payphone attacker (its body once ActorAttack made one, else `payphoneLock`'s visible placement), then the Player.
// `use` runs while the payphone placement's stand-in state is alive.
template <class Use>
static auto withCityLockObjects(CityPlayback& playback, const CityOpening& opening,
                                const CityCinematicPlacement* payphoneLock, Use&& use)
{
    const auto lockObject = [&](const std::string& name, const MeleeBody& body) {
        if (!body.actor || !body.actor->npcRecord)
            throw std::logic_error("PlayerTest::getAttackableTarget: the fight NPC " + name + " has no NPC record.");
        const auto& record = *body.actor->npcRecord;
        CityLockObject object;
        object.name = name;
        object.position = body.pose->position;
        // LevelObject +4 as MeleeNpc's getAttackableTarget world reads it: the record's word, bit 2 also for a
        // tagged NPC (NPC::tagForKill), bit 0 for an enabled one (every object on this list is).
        object.flags4 = body.melee->flags4 | (body.opponent && body.opponent->taggedForKill ? 4u : 0u) | 1u;
        object.health = *body.health;
        object.dying = body.melee->clock.animation == 86 || body.melee->clock.animation == 175;
        object.category428 = record.fields[0];
        object.faction = body.opponent && body.opponent->faction ? *body.opponent->faction : record.fields[4];
        object.flags356 = body.melee->flags356;
        object.target = body.melee->target;
        object.body = body;
        return object;
    };
    std::vector<CityLockObject> objects;
    for (auto& [name, opponent] : playback.locoOpponents) {
        // A disabled Character is on list 2 (LevelObject::disable 0x316e81), not on list 0.
        if (opponent.disabled) continue;
        const auto* actor = meleeActorNamed(opening, name);
        if (!actor) continue;
        objects.push_back(lockObject(name, MeleeBody{&opponent.melee, &opponent.pose, &opponent.health, actor,
                                                     &opponent, name, false}));
    }
    // The payphone attacker before its ActorAttack (29) stands at its WaitForLock placement with NPC::Load's words.
    CityMeleeState lockMelee;
    std::optional<CityPlayerPose> lockPose;
    int32_t lockHealth = playback.payphoneOpponentHealth;
    if (playback.payphonePursuer && playback.payphoneAttack) {
        if (!playback.payphoneOpponentDisabled)
            objects.push_back(lockObject(playback.payphoneAttack->attacker,
                                         MeleeBody{&playback.payphoneMelee, &*playback.payphonePursuer,
                                                   &playback.payphoneOpponentHealth,
                                                   meleeActorNamed(opening, playback.payphoneAttack->attacker), nullptr,
                                                   playback.payphoneAttack->attacker, false}));
    } else if (payphoneLock && payphoneLock->visible && !playback.payphoneOpponentDisabled) {
        const auto* actor = meleeActorNamed(opening, payphoneLock->actor);
        if (actor && actor->npcRecord) lockMelee.flags4 = actor->npcRecord->flags4;
        lockPose = CityPlayerPose{payphoneLock->position, authoredPoseYaw(payphoneLock->rotationDegrees[2])};
        objects.push_back(lockObject(payphoneLock->actor, MeleeBody{&lockMelee, &*lockPose, &lockHealth, actor, nullptr,
                                                                    payphoneLock->actor, false}));
    }
    CityLockObject self;
    self.name = "Player";
    self.player = true;
    self.position = playback.player->position;
    self.front = meleeFront(meleeRotation(playback.player->yaw));
    self.flags4 = 1u;
    self.health = playback.playerHealth;
    self.body = MeleeBody{&playback.playerCombat, &*playback.player, &playback.playerHealth, &openingPlayer(opening),
                          nullptr, "Player", true};
    objects.push_back(std::move(self));
    return use(objects);
}

std::optional<std::string> CityPlayback::playerAttackableTarget(const CityOpening& opening, const CityTerrain&,
                                                                const CityCinematicPlacement* payphoneLock)
{
    if (!opening.payphone || !player) return std::nullopt;
    if (!factions) throw std::logic_error("PlayerTest::getAttackableTarget: CityPlayback has no Factions::s_factions.");
    return withCityLockObjects(*this, opening, payphoneLock, [&](std::vector<CityLockObject>& objects) {
        CityPlayerLockWorld world(objects, *factions, viewFrustum.get());
        // The player's current Weapon (WeaponManager::getCurrentWeapon 0x3314b9): Fists (Character +388's words,
        // metatype 50, loaded as Weapon::Load leaves it) or (OG-496) the WeaponManager's current gun.
        MeleeGun weapon(*this, *opening.payphone, objects.back().body);
        auto* gun = weapon.playerWeapon();
        const auto found = gun ? retailPlayerGetAttackableTarget(world, world, world.playerToken(), gun, nullptr)
                               : weapon.withLoaded([&](RetailWeaponState& fists) {
            return retailPlayerGetAttackableTarget(world, world, world.playerToken(), &fists, nullptr);
        });
        if (!found) return std::optional<std::string>{};
        const auto& object = world.object(found);
        if (object.player) throw std::logic_error("PlayerTest::getAttackableTarget took the Player (s_type 8).");
        return std::optional<std::string>{object.name};
    });
}

std::optional<std::string> CityPlayback::tappedTarget(const CityOpening& opening,
                                                      const std::array<std::array<float, 3>, 2>& ray,
                                                      uint32_t flags240, const CityCinematicPlacement* payphoneLock)
{
    if (!opening.payphone || !player) return std::nullopt;
    return withCityLockObjects(*this, opening, payphoneLock, [&](std::vector<CityLockObject>& objects) {
        // getClickedTarget 0x332cf5's reads of each list-0 object: isEnabled (0x332d48), the scene node's isVisible
        // (+0x10, vt+0x48: a disabled Character is on list 2 and a payphone placement is listed only when visible),
        // isVisibleOnScreen 0x31696d (0x332d62), +4 bit 2 (0x332d6c), vt+0x54 isDead (0x332d74), vt+0x5c getSkinMesh
        // (0x332d80), vt+0x30 GetPosition (0x332d90) and the skin mesh's box: getBoundingBox (vt+0x30, s_type 5) or
        // getTransformedBoundingBox (vt+0x34, s_type 3), both CSkinnedMeshSceneNode's mesh box (SKIN_BOUNDS.md:
        // 0x2b2565 applies no node transform), meleeSkinBox. isVisibleOnScreen and the box are pure, so they are
        // only computed for an object the other tests let through.
        std::vector<RetailCameraClickCandidate> candidates;
        candidates.reserve(objects.size());
        for (size_t i = 0; i < objects.size(); ++i) {
            const auto& object = objects[i];
            RetailCameraClickCandidate candidate;
            candidate.object = static_cast<RetailCameraObject>(i);
            candidate.type = object.player ? 8 : 5;
            candidate.enabled = (object.flags4 & 1u) != 0;
            candidate.sceneNodeVisible = true;
            candidate.clickable = (object.flags4 & 4u) != 0;
            candidate.dead = object.health <= 0;
            candidate.hasMesh = object.body.actor && !object.body.actor->skins.empty();
            candidate.position = object.position;
            if (candidate.enabled && candidate.clickable && !candidate.dead && candidate.hasMesh) {
                if (!viewFrustum)
                    throw std::logic_error("LevelObject::isVisibleOnScreen 0x31696d: CityPlayback has no camera view "
                                           "frustum (CityPlayback::viewFrustum, bound by the renderer).");
                const auto box = meleeSkinBox(object.body);
                candidate.visibleOnScreen = retailBatchFrustumIntersects(*viewFrustum, box);
                candidate.box = candidate.transformedBox = {box.minimum, box.maximum};
            }
            candidates.push_back(candidate);
        }
        // tappedTarget 0x332f95: primary first (0x33303c), then not (0x33307a); a dead hit is none (0x33304a).
        auto hit = retailCameraClickedTarget(candidates, ray, true, flags240);
        if (hit == retailCameraNull) hit = retailCameraClickedTarget(candidates, ray, false, flags240);
        if (hit == retailCameraNull || candidates.at(static_cast<size_t>(hit)).dead) return std::optional<std::string>{};
        const auto& object = objects.at(static_cast<size_t>(hit));
        if (object.player) throw std::logic_error("CameraManager::getClickedTarget took the Player (no +4 bit 2).");
        return std::optional<std::string>{object.name};
    });
}

bool CityPlayback::acquirePayphoneLock(const CityOpening& opening, const CityTerrain& terrain,
                                       const CityCinematicPlacement& lockTarget)
{
    const auto target = playerAttackableTarget(opening, terrain, &lockTarget);
    return target && *target == lockTarget.actor;
}

std::optional<float> CityPlayback::payphoneBearing(const CityOpening& opening) const
{
    if (!opening.payphone || !player || !payphoneActive || payphoneReached) return {};
    const bool inCar = vehicle && vehicle->occupied;
    const auto& position = inCar ? vehicle->position : player->position;
    const auto facing = (inCar ? vehicle->yaw : authoredPoseYaw(openingPlayer(opening).rotationDegrees[2])) * radians;
    const auto direction = add(opening.payphone->destination.position, scale(position, -1));
    return std::atan2(direction[0], -direction[1]) - facing;
}

std::optional<std::array<float, 3>> CityPlayback::vehicleObjectivePosition(const CityOpening& opening) const
{
    if (!opening.vehicleActor || !opening.checkpoint || !timeAfterCheckpointMs || enteredVehicle ||
        *timeAfterCheckpointMs < opening.checkpoint->nextTutorial.startMs) return {};
    return vehicle ? vehicle->position : opening.actors.at(*opening.vehicleActor).position;
}

bool CityPlayback::acknowledgeFailure(double deltaMs, bool pressed)
{
    if (!missionFailure || failureAcknowledged) return false;
    failureElapsedMs += deltaMs;
    // OG-456: GSFailure::update 0x2e20dd: +8 (1000 from GSFailure::ctor) -= the frame time (0x2e210c); while +8 > 0
    // it returns (0x2e211e / 0x2e2142) whether or not AnimObject::IsAnimOver; at +8 <= 0 it asks
    // ScriptManager::checkScreenPress (0x2e2154), also before the caption animation is over (that animation
    // only gates draw2d's texts).
    if (!pressed || failureElapsedMs < 1000) return false;
    // OG-462: the press ends in popState (0x2e2206); the attempt is rewound by the next ScriptManager::update.
    failureAcknowledged = true;
    return true;
}

bool CityPlayback::rewindFailedAttempt(const CityOpening& opening, RetailMission& mission,
                                       RetailMissionHost& missionHost, bool playerSeatedInCar, bool scriptCar)
{
    if (!missionFailure || !failureAcknowledged) return false;
    // OG-149: the retry deletes the failed attempt's conditions through the Mission (a no-op after
    // Mission::fail or Mission::idle, which already deleted them).
    retailMissionClearConditions(mission, missionHost, missionConditions);
    if (nextMissionVehicleActive) {
        // OG-462: no rebuild. A scripted mission's rewind leaves the player where GSFailure left him (a non-death
        // retry calls no PlayerTest::Respawn; a death's Respawn ran at the press) and keeps the cash, the paid
        // missions and the health. Script::rewind 0x3399f1 of the action-active car: kept (+4 |= 0x400, 0x339c32)
        // only for a player seated in it, else Vehicle::disable (vt+0x78, 0x339afa).
        missionFailure.reset();
        failureAcknowledged = false;
        failureElapsedMs = 0;
        // OG-579: a CityPlayback car that is not the rewound script's (`scriptCar` false) is no action object of it.
        if (scriptCar && !playerSeatedInCar) vehicle.reset();
        else if (scriptCar && vehicle) vehicle->rewindKept = true; // OG-495 review: +4 |= 0x400 (0x339c32)
        nextMissionVehicleAcquired = false;
        return true;
    }
    const auto failures = missionFailureCount;
    // OG-443: the condition objects reach Application::GetInstance()->GetHudManager() (Application +0x4c),
    // which the retry does not rebuild: the replayed MissionConditionProtectCar ctor 0x337718 calls
    // CHudManager::useDriveBadBGInSpyGauge 0x323820 on the same HUD. Rebuilding the playback keeps the
    // list's CHudManager and PlayerTest bindings (bindSpyGauge / bindPlayer).
    auto* const spyGauge = missionConditions.spyGaugeHud();
    auto* const missionPlayer = missionConditions.boundPlayer();
    // OG-462: no rewind statement touches the player's cash (PlayerTest) or the paid missions: rewindRunningScripts,
    // Script::rewind, Mission::idle and GSFailure's press store neither (a death's Revive took its penalty at the
    // press). The rebuild keeps them.
    const auto cash = playerCash;
    const auto paid = openingMissionsPaid;
    *this = CityPlayback{};
    missionConditions.bindSpyGauge(spyGauge);
    missionConditions.bindPlayer(missionPlayer);
    missionFailureCount = failures;
    playerCash = cash;
    openingMissionsPaid = paid;
    elapsedMs = opening.handoffMs;
    nextDialogue = std::lower_bound(opening.dialogue.begin(), opening.dialogue.end(), elapsedMs,
        [](const CityDialogue& line, double time) { return line.startMs < time; }) - opening.dialogue.begin();
    dialogueHoldMs.resize(nextDialogue);
    return true;
}

bool CityPlayback::rewindRunningScriptsOnly(RetailMission& mission, RetailMissionHost& missionHost)
{
    if (!missionFailure || !failureAcknowledged) return false;
    // The Mission is idle (no condition registered outside an attempt); the clear is the same no-op as after Mission::idle.
    retailMissionClearConditions(mission, missionHost, missionConditions);
    missionFailure.reset();
    failureAcknowledged = false;
    failureElapsedMs = 0;
    return true;
}

bool CityPlayback::failLostRace(RetailMission& mission, RetailMissionHost& missionHost)
{
    if (!script33Race || !script33Race->finished || script33Race->rank == 1 || missionFailure) return false;
    const auto failures = mission.failureCount();
    mission.fail(missionHost);
    if (mission.failureCount() == failures) return false;
    missionFailure = -1;
    ++missionFailureCount;
    return true;
}

void CityPlayback::advance(const CityOpening& opening, double deltaMs, bool pressed)
{
    // Gameplay continues after the opening sequence. Camera handoffs use this
    // same clock; clamping it to the last cinematic frame freezes every later
    // entry/exit transition and prevents the vehicle camera from updating.
    // Standalone cinematic timelines still use the bounded overload below.
    if (!activeDialogue && elapsedMs >= opening.durationMs)
        elapsedMs += std::max(0., deltaMs);
    else
        advance(opening.dialogue, opening.durationMs, deltaMs, pressed);
}

void CityPlayback::advance(const std::vector<CityDialogue>& dialogue, uint32_t durationMs, double deltaMs, bool pressed)
{
    if (activeDialogue) {
        const auto index = *activeDialogue;
        auto& held = dialogueHoldMs[index];
        const auto duration = dialogue[index].durationMs;
        held += deltaMs;
        if ((!duration && !pressed) || (duration && held < duration)) return;
        activeDialogue.reset();
        deltaMs = duration ? held - duration : 0;
        if (duration) held = duration;
    }
    elapsedMs = std::min<double>(durationMs, elapsedMs + deltaMs);
    if (nextDialogue < dialogue.size() && elapsedMs >= dialogue[nextDialogue].startMs) {
        const auto start = dialogue[nextDialogue].startMs;
        dialogueHoldMs.push_back(elapsedMs - start);
        activeDialogue = nextDialogue++;
        elapsedMs = start;
    }
}

void CityPlayback::advance(const std::vector<CityDialogue>& dialogue, const std::vector<CityTimelineBlock>& blocks,
                           uint32_t durationMs, double deltaMs, bool pressed, const CityTimelineRelease& released,
                           bool skipping)
{
    if (!skipping) return advanceSection(dialogue, blocks, durationMs, deltaMs, pressed, released);
    // OG-541: ScriptManager +0x14 > 0. Dialog (56) returns true at once (unknown40 = -1, setText(2, -1),
    // hideDialogArrow, +0x38 SetAnim(-1): Script.cpp case 56), Wait (57) stores unknown40 = -1 and returns true, so the
    // clock runs on to the next block (the scene's 16) or the scene's end within this update: each step either holds a
    // block, starts the next dialogue line (which then ends at once) or reaches the end. A held block that is not
    // released stops it (the 15 still waits for +16 == 2).
    const double before = elapsedMs;
    activeDialogue.reset();
    advanceSection(dialogue, blocks, durationMs, double(durationMs), false, released);
    while (!heldBlock && (activeDialogue || elapsedMs < durationMs)) {
        activeDialogue.reset();
        advanceSection(dialogue, blocks, durationMs, double(durationMs), false, released);
    }
    // OG-556: the commands between the two clocks were read in this skipped run (CityCinematicSkips).
    if (elapsedMs > before) skippedCommands.spans.emplace_back(before, elapsedMs);
}

bool CityCinematicSkips::skipped(double commandMs) const
{
    return std::any_of(spans.begin(), spans.end(),
                       [&](const auto& span) { return span.first < commandMs && commandMs <= span.second; });
}

void CityPlayback::advanceSection(const std::vector<CityDialogue>& dialogue, const std::vector<CityTimelineBlock>& blocks,
                                  uint32_t durationMs, double deltaMs, bool pressed, const CityTimelineRelease& released)
{
    if (heldBlock) {
        // Script::execute asks the blocking command again each update: it returns 0 until ScriptManager +16 changes.
        const auto left = released(*heldBlock);
        if (!left) return;
        // The commands after it run in the update whose bar switch released it: the clock stands at the block's time
        // and goes on with the frame time left after that update.
        elapsedMs = blocks[*heldBlock].timeMs;
        heldBlock.reset();
        deltaMs = std::clamp(*left, 0., std::max(0., deltaMs));
    }
    if (activeDialogue) {
        const auto index = *activeDialogue;
        auto& held = dialogueHoldMs[index];
        const auto duration = dialogue[index].durationMs;
        held += deltaMs;
        if ((!duration && !pressed) || (duration && held < duration)) return;
        activeDialogue.reset();
        deltaMs = duration ? held - duration : 0;
        if (duration) held = duration;
    }
    const double before = elapsedMs;
    elapsedMs = std::min<double>(durationMs, elapsedMs + deltaMs);
    if (nextBlock < blocks.size()) {
        const auto& block = blocks[nextBlock];
        // A dialogue line at the block's own time runs first when the block follows it (a 16 after a Dialog), and is
        // not started before a block that precedes it (a 15).
        const bool dialogueFirst = nextDialogue < dialogue.size() && elapsedMs >= dialogue[nextDialogue].startMs &&
                                   (dialogue[nextDialogue].startMs < block.timeMs ||
                                    (dialogue[nextDialogue].startMs == block.timeMs && block.afterDialogue));
        if (!dialogueFirst && elapsedMs >= block.timeMs) {
            // Reached from an earlier clock: held just below its time, so the commands at its time wait for the
            // release (the timeline keeps no read order among entries of one time: those read before the block at its
            // time wait too); already at its time: held there (its entries ran).
            elapsedMs = before < block.timeMs ? std::nextafter(static_cast<double>(block.timeMs), 0.0)
                                              : static_cast<double>(block.timeMs);
            heldBlock = nextBlock++;
            return;
        }
    }
    if (nextDialogue < dialogue.size() && elapsedMs >= dialogue[nextDialogue].startMs) {
        const auto start = dialogue[nextDialogue].startMs;
        dialogueHoldMs.push_back(elapsedMs - start);
        activeDialogue = nextDialogue++;
        elapsedMs = start;
    }
}

bool CityPayphonePlayback::advance(const CityPayphoneRoute& route, double deltaMs, bool pressed,
                                   const std::function<void(const CityAudioCue&)>& audio)
{
    return advance(route.cinematicDialogue, route.cinematicAudio, route.cinematicDurationMs, deltaMs, pressed, audio);
}

void CityPayphonePlayback::beginAfterCinematicStart(bool releasedThisFrame)
{
    if (withBlocks || timeline.elapsedMs != 0 || timeline.nextBlock != 0 || timeline.heldBlock)
        throw std::logic_error("OG-540: a scene's pre-scene CinematicStart (15) marked after its timeline started.");
    withBlocks = true;
    timeline.nextBlock = 1;
    if (releasedThisFrame) timeline.heldBlock = 0;
}

bool CityPayphonePlayback::advance(const CityPayphoneRoute& route, double deltaMs, bool pressed,
                                   const std::function<void(const CityAudioCue&)>& audio,
                                   const CityTimelineRelease& released, bool skipping)
{
    return advance(route.cinematicDialogue, route.cinematicAudio, cityTimelineBlocks(route), route.cinematicDurationMs,
                   deltaMs, pressed, audio, released, skipping);
}

bool CityPayphonePlayback::advance(const CityMissionCinematic& scene, double deltaMs, bool pressed,
                                   const std::function<void(const CityAudioCue&)>& audio,
                                   const CityTimelineRelease& released, bool skipping)
{
    return advance(scene.dialogue, scene.audio, cityTimelineBlocks(scene), scene.durationMs, deltaMs, pressed, audio,
                   released, skipping);
}

bool CityPayphonePlayback::advance(const std::vector<CityDialogue>& dialogue, const std::vector<CityAudioCue>& cues,
                                   const std::vector<CityTimelineBlock>& blocks, uint32_t durationMs, double deltaMs,
                                   bool pressed, const std::function<void(const CityAudioCue&)>& audio,
                                   const CityTimelineRelease& released, bool skipping)
{
    // A playback first advanced without its blocks (the opening smoke's fixture scenes) keeps going without them.
    if (!withBlocks) withBlocks = true;
    if (!*withBlocks) {
        if (skipping) throw std::logic_error("OG-541: a skipped timeline cinematic advanced without its blocks.");
        return advance(dialogue, cues, durationMs, deltaMs, pressed, audio);
    }
    timeline.advance(dialogue, blocks, durationMs, deltaMs, pressed, released, skipping);
    while (nextAudio < cues.size() && cues[nextAudio].timeMs <= elapsedMs()) {
        const auto& cue = cues[nextAudio++];
        // OG-541 review: while blocking commands are skipped PlaySfx (60, 0x33acc6) and PlayMusic (62, 0x33addc) play
        // nothing (`if (!areBlockingCommandsSkipped())` around SoundManager::playEx / playPriority); StopSfx / StopMusic
        // (61 / 63, 0x33ae1e / 0x33aab0) have no skip branch and still stop.
        if (skipping && cue.action != CityAudioAction::stop) continue;
        if (audio) audio(cue);
    }
    return elapsedMs() >= durationMs && !activeDialogue() && !heldBlock();
}

bool CityPayphonePlayback::advance(const CityMissionCinematic& scene, double deltaMs, bool pressed,
                                   const std::function<void(const CityAudioCue&)>& audio)
{
    return advance(scene.dialogue, scene.audio, scene.durationMs, deltaMs, pressed, audio);
}

bool CityPayphonePlayback::advance(const std::vector<CityDialogue>& dialogue, const std::vector<CityAudioCue>& cues,
                                   uint32_t durationMs, double deltaMs, bool pressed,
                                   const std::function<void(const CityAudioCue&)>& audio)
{
    if (!withBlocks) withBlocks = false;
    if (*withBlocks) throw std::logic_error("OG-539: a timeline cinematic advanced with its blocks went on without them.");
    timeline.advance(dialogue, durationMs, deltaMs, pressed);
    while (nextAudio < cues.size() && cues[nextAudio].timeMs <= elapsedMs()) {
        const auto& cue = cues[nextAudio++];
        if (audio) audio(cue);
    }
    return elapsedMs() >= durationMs && !activeDialogue();
}

const CityCinematicPlacement* cityPayphonePlacement(const CityPayphoneRoute& route,
                                                   std::string_view actor, double elapsedMs)
{
    return cinematicPlacement(route.cinematicPlacements, actor, elapsedMs);
}

const CityMissionCinematic::Motion* cityCinematicMotion(const CityMissionCinematic& scene,
                                                       std::string_view actor, double elapsedMs)
{
    const auto* placement = cinematicPlacement(scene.placements, actor, elapsedMs);
    if (placement && !placement->visible) return nullptr;
    const auto cue = std::find_if(scene.motions.rbegin(), scene.motions.rend(), [&](const auto& entry) {
        return entry.travel.actor == actor && entry.travel.startMs <= elapsedMs &&
            (!placement || entry.travel.startMs >= placement->timeMs);
    });
    return cue == scene.motions.rend() ? nullptr : &*cue;
}

std::optional<std::array<float, 3>> cityTailingActorPosition(const CityMissionCinematic& scene,
    std::string_view actor, const CityTerrain& terrain, double elapsedMs)
{
    const auto* placement = cinematicPlacement(scene.placements, actor, elapsedMs);
    if (!placement || !placement->visible) return std::nullopt;
    const auto* motion = cityCinematicMotion(scene, actor, elapsedMs);
    auto position = motion ? cityCinematicTravelPosition(motion->travel, elapsedMs) : placement->position;
    if (const auto ground = terrain.groundContact(position, std::nullopt, 1500, 1500))
        position[2] = ground->height;
    return position;
}

float cityVehicleGetSpeed(const CityVehiclePose& vehicle)
{
    // Vehicle::GetSpeed 0x307ba5: +976 (|velocity|, m/s) / 1000.0f (0x447a0000) * 3600.0f
    // (0x45610000). CityVehiclePose::speed is cm/s.
    return std::abs(vehicle.speed) / 100.f / 1000.0f * 3600.0f;
}

CityVehiclePose& cityPlaybackCar(CityPlayback& playback, const CityOpening& opening, const std::string& vehicle,
                                 const char* callee)
{
    auto* car = playback.namedCar(opening, vehicle); // OG-579: left cars too
    if (!car)
        throw RetailScriptError(std::string("unbound host: ") + callee + " (" + vehicle + " is not the production car)");
    return *car;
}

RetailVehicle* cityScriptRetailVehicle(CityPlayback& playback, const CityOpening& opening, std::string_view vehicle)
{
    auto* car = playback.namedCar(opening, vehicle); // OG-579: left cars too
    return car && car->physics ? &car->physics->vehicle() : nullptr;
}

void cityBindVehicleReleased(const CityTerrain& terrain, std::function<void(RetailVehicle&)> released)
{
    if (terrain.heightmap) terrain.heightmap->bindVehicleReleased(std::move(released));
}

void cityBindExplosionAnimators(const CityTerrain& terrain, RetailColladaAnimatorDatabase* database)
{
    if (terrain.heightmap) terrain.heightmap->bindExplosionAnimators(database);
}

std::optional<CityVehiclePose> cityStagedVehiclePose(const CityMissionCinematic& scene,
    std::string_view actor, const CityTerrain& terrain, double elapsedMs, const CityCinematicSkips* skips)
{
    const auto* placement = cinematicPlacement(scene.placements, actor, elapsedMs);
    if (!placement || !placement->visible) return std::nullopt;
    CityVehiclePose initial{placement->position, authoredPoseYaw(placement->rotationDegrees[2])};
    if (const auto ground = terrain.groundContact(initial.position)) {
        initial.position[2] = ground->height;
        initial.groundTriangle = ground->triangle;
    }
    return cityCinematicVehiclePose(scene, actor, initial, terrain, elapsedMs, skips).value_or(initial);
}

std::optional<CityVehiclePose> cityCinematicVehiclePose(const CityMissionCinematic& scene,
    std::string_view actor, const CityVehiclePose& initial, const CityTerrain& terrain, double elapsedMs,
    const CityCinematicSkips* skips)
{
    const auto drive = std::find_if(scene.vehicleDrives.rbegin(), scene.vehicleDrives.rend(), [&](const auto& cue) {
        return cue.actor == actor && cue.startMs <= elapsedMs;
    });
    if (drive == scene.vehicleDrives.rend()) return std::nullopt;
    if (skips && skips->skipped(drive->startMs)) {
        // OG-556: CarDriveTo (52) read while skipped: ScriptManager::moveObject(car, target) (0x33ab0a -> 0x33ba96):
        // SetRotation(target GetRotation), SetPosition(target GetPosition); no Vehicle::setSpeed / driveToLocation, so
        // the car keeps its speed and stands on the target. PhysicAttributes::Init(GetMatID, GetTriID) stands for the
        // pose's ground triangle, taken under the target as cityStagedVehiclePose takes the staged one.
        auto vehicle = initial;
        vehicle.position = drive->destination;
        vehicle.yaw = authoredPoseYaw(drive->targetRotationDegrees[2]);
        vehicle.groundTriangle.reset();
        if (const auto ground = terrain.groundContact(vehicle.position)) {
            vehicle.position[2] = ground->height;
            vehicle.groundTriangle = ground->triangle;
        }
        return vehicle;
    }
    const auto direction = add(drive->destination, scale(initial.position, -1));
    const auto distance = std::hypot(direction[0], direction[1]);
    auto vehicle = initial;
    if (distance <= 0) return vehicle;
    const auto travelled = static_cast<float>(std::min<double>(distance, (elapsedMs - drive->startMs) * drive->speedCmPerMs));
    vehicle.position = add(initial.position, scale(direction, travelled / distance));
    if (const auto ground = terrain.groundContact(vehicle.position, initial.groundTriangle, 150, 150))
        vehicle.position[2] = ground->height;
    vehicle.yaw = std::atan2(direction[0], -direction[1]) / radians;
    vehicle.wheelTravel += travelled;
    return vehicle;
}

static std::pair<std::array<float, 3>, std::array<float, 3>>
sampleCinematicTravel(const CityCinematicWalk& travel, double elapsedMs)
{
    const auto fraction = travel.durationMs ? static_cast<float>(
        std::clamp((elapsedMs - travel.startMs) / travel.durationMs, 0., 1.)) : 1.f;
    if (travel.waypoints.empty()) {
        const auto direction = add(travel.to, scale(travel.from, -1));
        return {add(travel.from, scale(direction, fraction)), direction};
    }

    auto previous = travel.from;
    float total = 0;
    for (const auto& point : travel.waypoints) {
        total += std::hypot(point[0] - previous[0], point[1] - previous[1]);
        previous = point;
    }
    // OG-443: a finished walk is at `to`, where arriveCityCinematicWalk stopped it (Stop() keeps the position);
    // re-summing the legs in float would leave it a rounding error short of the last waypoint.
    auto remaining = fraction < 1.f ? fraction * total : std::numeric_limits<float>::infinity();
    previous = travel.from;
    std::array<float, 3> direction{};
    for (const auto& point : travel.waypoints) {
        const auto segment = add(point, scale(previous, -1));
        const auto distance = std::hypot(segment[0], segment[1]);
        if (distance > 0) {
            direction = segment;
            if (remaining <= distance)
                return {add(previous, scale(segment, remaining / distance)), direction};
            remaining -= distance;
        }
        previous = point;
    }
    return {travel.to, direction};
}

std::array<float, 3> cityCinematicTravelPosition(const CityCinematicWalk& travel, double elapsedMs)
{
    return sampleCinematicTravel(travel, elapsedMs).first;
}

bool cityCinematicWalkSkipped(const CityCinematicWalk& travel, const CityCinematicSkips* skips)
{
    if (!skips || travel.followsPath || !skips->skipped(travel.startMs)) return false;
    if (travel.destinations.size() != 1)
        throw std::logic_error("OG-556: skipped walk of " + travel.actor + " has no single moveObject target.");
    return true;
}

std::array<float, 3> cityCinematicTravelPosition(const CityCinematicWalk& travel, double elapsedMs,
                                                 const CityCinematicSkips* skips)
{
    // OG-556: ScriptManager::moveObject's SetPosition(target->GetPosition()) (or teleportTo's) at the walk's time.
    if (elapsedMs >= travel.startMs && cityCinematicWalkSkipped(travel, skips)) return travel.destinations.front();
    return cityCinematicTravelPosition(travel, elapsedMs);
}

bool cityApplyCinematicMotion(CityCinematicPlacement& placement, const CityMissionCinematic& scene, double elapsedMs,
                              const CityCinematicSkips* skips)
{
    const auto* motion = cityCinematicMotion(scene, placement.actor, elapsedMs);
    if (!motion) return false;
    placement.position = cityCinematicTravelPosition(motion->travel, elapsedMs, skips);
    // OG-556: moveObject's SetRotation(target->GetRotation()) for a skipped walk; a walk keeps the placement's rotation.
    if (cityCinematicWalkSkipped(motion->travel, skips)) placement.rotationDegrees = motion->travel.targetRotationDegrees;
    return true;
}

CityCinematicPlacement citySkippedWalkTeleport(const CityCinematicWalk& travel)
{
    if (travel.destinations.size() != 1 || travel.followsPath)
        throw std::logic_error("OG-556: " + travel.actor + "'s walk has no single moveObject target.");
    if (!travel.targetTransformation)
        throw RetailScriptError("unbound host: PlayerTest::teleportTo of a skipped walk to an actor target (" +
                                travel.actor + ": the actor's GetMatID / GetTriID)");
    CityCinematicPlacement cue{travel.startMs, travel.actor, travel.destinations.front(), travel.targetRotationDegrees,
                               true};
    cue.playerTeleport = true;
    cue.targetMaterial = travel.targetMaterial;
    cue.targetTriangle = travel.targetTriangle;
    return cue;
}

bool CityRace::update(const CityPostFightScene::MissionCheckpoint& route, const CityVehiclePose* player,
                      std::int32_t rivalCurrentWaypoint, bool rivalFinished)
{
    if (finished) return false;
    if (playerWaypoint == route.script33RaceCourse.size()) {
        ++rank;
        finished = true;
        return false;
    }
    // Race::evaluate 0x338891 (0x3388b8..0x3388c6): PlayerTest::getVehicle 0x301231 (Character +0xc0, the vehicle
    // word) NULL loses. OG-460: `player` is that word's car (the caller passes NULL without it), so an exit press
    // loses once PlayerTest's exit ends (finishedStopDriving clears the word), not at the press.
    if (!player || rank > 0) {
        rank = 0;
        finished = true;
        return false;
    }

    const auto& checkpoint = route.script33RaceCourse[playerWaypoint];
    const auto dx = player->position[0] - checkpoint[0], dy = player->position[1] - checkpoint[1];
    const auto radius = route.script33RaceMarker->radius;
    const bool reached = dx * dx + dy * dy < radius * radius;
    if (reached) ++playerWaypoint;

    // OG-441: the opponent loop (0x338958..): its Vehicle drove itself this frame (VehicleController in RaceDriving,
    // Vehicle::_processAIFlags); a finished opponent (path && path->getSize() == getCurrentWaypoint()) takes a rank.
    if (rivalCurrentWaypoint < 0)
        throw std::logic_error("OG-441: the race rival's Vehicle reports a negative current waypoint.");
    rivalWaypoint = static_cast<size_t>(rivalCurrentWaypoint);
    if (rivalFinished) ++rank;
    return reached;
}

void poseCityActors(const CityOpening& opening, const std::vector<CitySkinRange>& skins,
                    const CityPlayback& playback, CityVertex* vertices, std::optional<double> payphoneMs,
                    std::optional<double> missionMs, const CityMissionCinematic* missionScene, const CityTerrain* terrain,
                    std::vector<CityArmedHand>* armedHands, const CityCinematicSkips* missionSkips,
                    const CityCinematicSkips* payphoneSkips)
{
    if (armedHands) armedHands->clear();
    const auto* route = opening.payphone && opening.payphone->postFight.nextCheckpoint
        ? &*opening.payphone->postFight.nextCheckpoint : nullptr;
    const bool tailing = route && missionScene == &route->postLcTail;
    const bool showLiveOpponents = !missionScene || (route && (missionScene == &route->locoCooperIntro || missionScene == &route->elToroInterlude ||
                                                     missionScene == &route->elToroDeparture || missionScene == &route->vanHandshake || missionScene == &route->vanPoliceReveal ||
                                                     missionScene == &route->script36Reinforcements));
    for (const auto& range : skins) {
        const auto& actor = opening.actors[range.actor];
        const auto elapsedMs = actor.payphoneOnly ? payphoneMs.value_or(-1) : playback.elapsedMs;
        const auto* player = playback.player && actor.name == "Player" ? &*playback.player : nullptr;
        if (elapsedMs < actor.startMs || elapsedMs >= actor.endMs) continue;
        const CityAnimationClip* clip = nullptr;
        double clipTime = 0;
        auto world = actorTransform(actor, player);
        const auto* missionPlacement = missionMs && missionScene && (player || actor.payphoneOnly)
            ? cinematicPlacement(missionScene->placements, actor.name, *missionMs) : nullptr;
        const auto* staging = missionPlacement ? missionPlacement : payphoneMs && opening.payphone &&
            (actor.payphoneOnly || (player && *payphoneMs < opening.payphone->cinematicDurationMs))
            ? cityPayphonePlacement(*opening.payphone, actor.name, *payphoneMs) : nullptr;
        const auto locoEntry = playback.locoOpponents.find(actor.name);
        const auto* loco = actor.payphoneOnly && showLiveOpponents && !missionPlacement && locoEntry != playback.locoOpponents.end() &&
            !locoEntry->second.disabled && !locoEntry->second.spied ? &locoEntry->second : nullptr;
        if (actor.payphoneOnly && !loco && opening.vehicleActor != range.actor && (!staging || !staging->visible)) continue;
        if (staging && staging->visible) {
            const auto position = tailing && missionPlacement && terrain
                ? cityTailingActorPosition(*missionScene, actor.name, *terrain, *missionMs).value_or(staging->position)
                : staging->position;
            const auto rotation = authoredPoseRotation(staging->rotationDegrees);
            world = placementTransform(position, rotation, actor.scale, rotation[2]);
        }
        const auto* pursuer = actor.payphoneOnly && playback.payphonePursuer && playback.payphoneAttack &&
            playback.payphoneAttack->attacker == actor.name ? &*playback.payphonePursuer : nullptr;
        if (loco) world = actorTransform(actor, &loco->pose);
        else if (pursuer) world = actorTransform(actor, pursuer);
        const auto* walk = !missionPlacement && actor.payphoneOnly && opening.payphone && opening.payphone->walk &&
            opening.payphone->walk->actor == actor.name && elapsedMs >= opening.payphone->walk->startMs
            ? &*opening.payphone->walk : nullptr;
        const auto* motion = missionPlacement ? cityCinematicMotion(*missionScene, actor.name, *missionMs) : nullptr;
        const auto* travel = motion ? &motion->travel : walk;
        const auto travelMs = motion ? *missionMs : elapsedMs;
        // OG-556: a walk read while blocking commands were skipped is ScriptManager::moveObject: the actor stands on the
        // target with its rotation from the walk's time and plays no walk clip.
        const bool skippedWalk = travel && travelMs >= travel->startMs &&
            cityCinematicWalkSkipped(*travel, motion ? missionSkips : payphoneSkips);
        if (skippedWalk) {
            const auto rotation = authoredPoseRotation(travel->targetRotationDegrees);
            world = placementTransform(travel->destinations.front(), rotation, actor.scale, rotation[2]);
        } else if (travel && travel->durationMs) {
            auto [position, direction] = sampleCinematicTravel(*travel, travelMs);
            if (tailing && terrain && motion) {
                position = cityTailingActorPosition(*missionScene, actor.name, *terrain, travelMs).value_or(position);
            } else if (terrain && !travel->waypoints.empty()) {
                if (const auto ground = terrain->groundContact(position, std::nullopt, 1500, 1500))
                    position[2] = ground->height;
            }
            const auto yaw = std::atan2(direction[0], -direction[1]) / radians;
            world = placementTransform(position, authoredPoseRotation(staging->rotationDegrees), actor.scale, yaw);
        }
        const CityActorAnimation* missionAnimation = nullptr;
        if (missionMs && missionScene && (missionPlacement || player)) {
            const auto track = missionScene->actorAnimations.find(actor.name);
            if (track != missionScene->actorAnimations.end()) {
                const auto& animations = track->second;
                const auto next = std::upper_bound(animations.begin(), animations.end(), *missionMs,
                    [](double time, const CityActorAnimation& animation) { return time < animation.startMs; });
                if (next != animations.begin()) missionAnimation = &*std::prev(next);
            }
        }
        if (opening.vehicleActor == range.actor) {
            if (!playback.vehicle) continue;
            const auto& vehicle = *playback.vehicle;
            const auto frame = vehicle.doorAction && vehicle.doorAction->vehicleDoor ? vehicleOwnDoorFrame(actor, vehicle)
                                                                                      : vehicleDoorFrame(actor, vehicle, opening);
            clip = frame.first;
            clipTime = frame.second;
            if (!clip) continue;
            world = vehicleTransform(actor, vehicle);
        } else if (!missionPlacement && player && playback.vehicle && opening.vehicleCharacterClips &&
                   (playback.vehicle->doorAction || (playback.vehicle->occupied && opening.vehicleSeated))) {
            const auto& vehicle = *playback.vehicle;
            const auto frame = vehicleCharacterFrame(opening, vehicle);
            clip = frame.first;
            clipTime = frame.second;
            const auto side = vehicle.doorAction ? vehicle.doorAction->side : 0;
            world = vehicleCharacterTransform(actor, opening.actors[*opening.vehicleActor], vehicle,
                                              (*opening.vehicleCharacterClips)[side], *clip);
        } else if (motion && !skippedWalk && travelMs < double(motion->travel.startMs) + motion->travel.durationMs) {
            clip = &motion->clip;
            clipTime = std::fmod(travelMs - motion->travel.startMs, clip->durationMs);
        } else if (missionAnimation) {
            const auto& animation = *missionAnimation;
            const auto time = *missionMs - animation.startMs;
            clip = time < animation.first.durationMs ? &animation.first : &animation.loop;
            clipTime = time < animation.first.durationMs ? time :
                std::fmod(time - animation.first.durationMs, animation.loop.durationMs);
        } else if (player && cityPlayerCombatClip(actor, playback).first &&
                   // OG-622: PlayerTest's idle on the clock stays under the payphone staging's own player clips (script
                   // SetAnimation words CityRender keeps on the staging timeline, not on this clock), as its -1 did.
                   !(!missionPlacement && staging && staging->visible && playback.playerMoveOnClock &&
                     (playback.playerCombat.clock.animation == 165 || playback.playerCombat.clock.animation == 166))) {
            // OG-453: the clip Character::punch / kick selected on the player's clock (its root motion ignored).
            // OG-457: any clip there: the punched reactions, 89 and 96 too (cityPlayerCombatClip).
            std::tie(clip, clipTime) = cityPlayerCombatClip(actor, playback);
        } else if (loco && cityCarHitClipShown(loco->health, loco->melee) && cityMeleeClip(actor, loco->melee).first) {
            // OG-487: a car hit's clip on the melee clock (Character::hitByCar's 17..21, the get-up 164, the dead NPC's
            // last frame), over the defeat clip and the ranged model's aim.
            std::tie(clip, clipTime) = cityMeleeClip(actor, loco->melee);
        } else if (loco && loco->health == 0 && actor.defeatAnimation) {
            const auto& defeat = *actor.defeatAnimation;
            clip = loco->defeatMs < defeat.first.durationMs ? &defeat.first : &defeat.loop;
            clipTime = loco->defeatMs < defeat.first.durationMs ? loco->defeatMs :
                std::fmod(loco->defeatMs - defeat.first.durationMs, defeat.loop.durationMs);
        } else if (loco && (loco->rangedTarget || loco->aiming) && actor.scriptedAim) {
            clip = &*actor.scriptedAim;
            clipTime = std::fmod(loco->pose.clipTimeMs, clip->durationMs);
        } else if (loco && cityMeleeClip(actor, loco->melee).first) {
            std::tie(clip, clipTime) = cityMeleeClip(actor, loco->melee); // OG-415: the melee AI's clock
        } else if (loco && loco->pose.walking && actor.pursuitWalk) {
            clip = &*actor.pursuitWalk;
            clipTime = std::fmod(loco->pose.clipTimeMs, clip->durationMs);
        } else if (loco) {
            clip = &*actor.fightIdle;
            clipTime = std::fmod(loco->pose.clipTimeMs, clip->durationMs);
        } else if (pursuer && cityCarHitClipShown(playback.payphoneOpponentHealth, playback.payphoneMelee) &&
                   cityMeleeClip(actor, playback.payphoneMelee).first) {
            std::tie(clip, clipTime) = cityMeleeClip(actor, playback.payphoneMelee); // OG-487
        } else if (pursuer && playback.payphoneOpponentHealth == 0 && actor.defeatAnimation) {
            const auto& defeat = *actor.defeatAnimation;
            const auto time = playback.payphoneDefeatMs;
            clip = time < defeat.first.durationMs ? &defeat.first : &defeat.loop;
            clipTime = time < defeat.first.durationMs ? time :
                std::fmod(time - defeat.first.durationMs, defeat.loop.durationMs);
        } else if (pursuer && cityMeleeClip(actor, playback.payphoneMelee).first) {
            std::tie(clip, clipTime) = cityMeleeClip(actor, playback.payphoneMelee); // OG-415
        } else if (pursuer && pursuer->walking && actor.pursuitWalk) {
            clip = &*actor.pursuitWalk;
            clipTime = std::fmod(pursuer->clipTimeMs, clip->durationMs);
        } else if (player && !missionPlacement && staging && staging->visible) {
            const auto& animations = opening.payphone->playerAnimations;
            const auto next = std::upper_bound(animations.begin(), animations.end(), *payphoneMs,
                [](double time, const CityActorAnimation& animation) { return time < animation.startMs; });
            if (next == animations.begin()) {
                if (actor.animations.empty()) continue;
                clip = &actor.animations.back().loop;
                clipTime = std::fmod(*payphoneMs - staging->timeMs, clip->durationMs);
            } else {
                const auto& animation = *std::prev(next);
                const auto time = *payphoneMs - animation.startMs;
                clip = time < animation.first.durationMs ? &animation.first : &animation.loop;
                clipTime = time < animation.first.durationMs ? time :
                    std::fmod(time - animation.first.durationMs, animation.loop.durationMs);
            }
        } else {
            if (actor.animations.empty()) continue;
            const auto next = std::upper_bound(actor.animations.begin(), actor.animations.end(), elapsedMs,
                [](double time, const CityActorAnimation& animation) { return time < animation.startMs; });
            const bool entering = next == actor.animations.begin();
            const auto& animation = entering ? actor.animations.front() : *std::prev(next);
            const auto start = entering ? actor.startMs : animation.startMs;
            auto time = elapsedMs - start;
            if (!actor.payphoneOnly)
                for (size_t i = 0; i < playback.dialogueHoldMs.size(); ++i)
                    if (opening.dialogue[i].startMs >= start) time += playback.dialogueHoldMs[i];
            const bool loop = entering || time >= animation.first.durationMs;
            // OG-498: PlayerTest's own run / idle is getSpecificAnimation(188 / 165): with a carried two-handed gun its
            // 189 / 166 clip (cityPlayerOwnClip), else the unarmed run and the actor's idle.
            const auto* own = player ? cityPlayerOwnClip(playback, actor, player->walking) : nullptr;
            clip = player ? (own ? own : player->walking ? &opening.run : &actor.animations.back().loop)
                          : (loop ? &animation.loop : &animation.first);
            const auto loopTime = entering ? time : time - animation.first.durationMs;
            clipTime = player ? std::fmod(player->clipTimeMs, clip->durationMs)
                              : (loop ? std::fmod(loopTime, clip->durationMs) : time);
        }
        // OG-614: a clip on the player's Character clock is drawn as Character::updateAnimation 0x2f3489 left it, for
        // every clip (0x2f367a..0x2f368a run whatever +149): the root at its setPosition, the node raised by +156
        // (cityPlayerClockSkeleton). PlayerTest's own idle and run (this clock's -1: the pose's walk and clipTimeMs) are
        // not on this clock and keep the stick run's root removal.
        const bool clockSkeleton = player && clip == cityPlayerCombatClip(actor, playback).first &&
                                   cityPlayerClockRoot(playback.playerCombat);
        const bool removeRootMotion = (player && player->walking &&
                                       (clip == &opening.run || clip == cityPlayerOwnClip(playback, actor, true))) ||
            ((walk || pursuer || loco) && clip->name == "move_walk") || (motion && clip == &motion->clip) ||
            // OG-608: the jump-out clips' root motion moves the pose (cityPlayerJumpOutRootMotion's linear split).
            (cityOg614LegacyRootMotion() && player &&
             (playback.playerCombat.clock.animation == 7 || playback.playerCombat.clock.animation == 8) &&
             clip == cityPlayerCombatClip(actor, playback).first);
        const auto transforms = clockSkeleton
            ? cityPlayerClockSkeleton(actor, playback.playerCombat, *clip, clipTime, world)
            // OG-696: every clip of a fight NPC or attacker (its melee clock's, and the defeat, aim, walk and idle stand-ins).
            : (loco || pursuer) && opening.vehicleActor != range.actor
            ? cityNpcClipSkeleton(actor.model, *clip, clipTime)
            : animatedSkeleton(actor.model, *clip, clipTime, removeRootMotion);
        if (opening.vehicleActor != range.actor)
            cityReportDrawnRoot(actor, missionPlacement ? "cinematic" : loco ? "fighter" : pursuer ? "attacker" : "actor", clip->name,
                                world, transforms);
        if (range.node) range.node->origin = point(world, transforms.at(range.nodeIndex)[3]);
        // OG-431: an armed melee body's gun hangs from its hand weapon nodes on the skeleton drawn here (NPC::equipWeapon
        // 0x2fe269 / attachWeaponToHand 0x2fd4bd). A defeated body shows none (NPC::die's weapon drop is not ported).
        const auto* armed = loco && loco->health > 0 ? &loco->melee
            : pursuer && playback.payphoneOpponentHealth > 0 ? &playback.payphoneMelee : nullptr;
        // OG-496: the Player on foot holds its WeaponManager's current gun (WeaponManager::setWeapon 0x331821's hand
        // nodes, WeaponManager::getRHWeaponNode / getLHWeaponNode: r_h_weapon-node / l_h_weapon-node), its muzzle flash
        // shown by Weapon::shoot (the player's CityMeleeState::Weapon::muzzleShownMs, MeleeGun).
        std::optional<uint32_t> playerGunMetatype;
        // OG-504: none while hideMesh hides the Player's node (sniping: the gun hangs from that node's skeleton).
        if (player && playback.playerHealth > 0 && !(playback.vehicle && playback.vehicle->occupied) &&
            !playback.playerMeshHidden() && playback.playerArmory)
            if (auto* manager = playback.playerArmory->weaponManager())
                if (auto* current = manager->getCurrentWeapon();
                    current && current->weaponType() != 0 && cityPlayerGunCarried(actor, *current)) // OG-496 review
                    playerGunMetatype = playback.playerArmory->weaponMetatype(*current);
        if (playerGunMetatype) armed = &playback.playerCombat;
        if (armedHands && armed && (armed->weapon.type != 0 || playerGunMetatype) &&
            std::none_of(armedHands->begin(), armedHands->end(), [&](const CityArmedHand& hand) { return hand.name == actor.name; })) {
            const auto right = meleeNodeIndex(actor, "r_h_weapon-node");
            const auto left = meleeNodeIndex(actor, "l_h_weapon-node");
            if (!right || !left)
                throw std::logic_error("CityRender: armed " + actor.name + " has no hand weapon nodes (NPC::Load's getSceneNodeFromName).");
            CityArmedHand hand;
            hand.name = actor.name;
            hand.metatype = playerGunMetatype ? *playerGunMetatype : armed->weapon.metatype;
            hand.rightHand = sceneMatrix(compose(world, transforms.at(*right)));
            hand.leftHand = sceneMatrix(compose(world, transforms.at(*left)));
            // OG-504: the Player's current gun shows only its own flash (a switched-to gun's starts hidden).
            if (!playerGunMetatype || armed->weapon.muzzleMetatype == playerGunMetatype)
                hand.muzzleShownMs = armed->weapon.muzzleShownMs;
            armedHands->push_back(std::move(hand));
        }
        const auto* vehicle = opening.vehicleActor == range.actor ? &*playback.vehicle : nullptr;
        poseSkinnedMesh(actor.model, actor.skins[range.skin], transforms, world, vehicle,
                        vertices + range.firstVertex);
    }
}

void poseCityActors(const CityOpening& opening, const std::vector<CitySkinRange>& skins,
                    double elapsedMs, CityVertex* vertices)
{
    CityPlayback playback;
    playback.elapsedMs = elapsedMs;
    poseCityActors(opening, skins, playback, vertices);
}

// ---------------------------------------------------------------------------
// OG-138: production integration of the original static city batch grid, the
// GS3DStuff visibility pass and the CustomBillboardSceneNode animation.
namespace {

// GS3DStuff::updateVisibility host over the reconstructed city graph after load step 4.
// Scene-node identities are RetailVisibilityWorld graph indices; `bulletManager` is the
// extra identity of GS3DStuff::s_bulletManager.
class CityVisibilityHost final : public RetailVisibilityHost {
public:
    std::vector<RetailVisibilityGraphNode> graph;
    std::vector<uint8_t> detached;  // compiled by compileBatch and detached by drawAll (CleanParents)
    std::vector<uint8_t> shown;     // ISceneNode::IsVisible
    std::vector<uint32_t> lights;
    uint32_t bulletManager = 0;

    uint32_t type(uint32_t node) const override
    {
        return node == bulletManager ? retailVisibilityUnknownType : graph.at(node).type;
    }
    bool visible(uint32_t node) const override { return shown.at(node) != 0; }
    void setVisible(uint32_t node, bool value) override { shown.at(node) = value; }
    std::vector<uint32_t> children(uint32_t node) const override
    {
        std::vector<uint32_t> result;
        if (node == bulletManager) return result;
        for (const auto child : graph.at(node).children)
            if (!detached[child]) result.push_back(child);
        return result;
    }
    // Production has no original SpawnPoint instances or Box2D static-body host behind this
    // pass yet (VISIBILITY.md): CitySpawnScheduler and the collision terrain keep their paths.
    void updateSpawnPoint(int32_t, uint32_t) override {}
    void destroyCollisionBodies(int32_t) override {}
    void createCollisionBodies(int32_t) override {}
    // No production object is a canonical LevelObject of GameObjectManager list 0, and the
    // sun glow, sky box, player nodes, explosion, blood and impacts have no production scene
    // nodes; the bullet manager exists with no trace children (VISIBILITY.md).
    RetailVisibilityDynamic dynamicScene() override
    {
        RetailVisibilityDynamic scene;
        scene.bulletManager = bulletManager;
        scene.lights = lights;
        return scene;
    }
};

// OG-383: FNV-1a over raw bytes (the billboard pose digest; the float words are hashed bit-exactly).
void cityDigestBytes(uint64_t& h, const void* data, size_t size)
{
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i) h = (h ^ bytes[i]) * 0x100000001b3ull;
}

uint64_t cityRenderableDigest(const std::vector<RetailVisibilityEntry>& list)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (const auto& entry : list) {
        const uint32_t value = entry ? *entry : 0xffffffffu;
        for (int i = 0; i < 4; ++i) h = (h ^ ((value >> (8 * i)) & 0xff)) * 0x100000001b3ull;
    }
    return h;
}

// OG-378: the scene manager's root (CSceneManager's own ISceneNode) as the parent of the city's root children on
// the switch-off path. Nothing moves the root: its relative stays the ctor's identity, so its stored +0x24 is the
// identity, and updateAbsolutePosition 0x273141 never recomputes it (parentless, no 0xbf flag bit). The ctor
// leaves 0x40 set (flags 0x240, RetailActorSceneNode) and the first root walk's ISceneNode::OnAnimate 0x273335
// clears it (0x273392); that walk is one of the load loop's Application::_Draw scene updates (every load update
// walks the root, OG-373), so every walk after the load sees it clear. The absolute's definitelyIdentity byte is clear (the ctor's update recomposes).
// RetailWorldSession reads the same three values from its RetailActorGraph root (tests/world_session.cpp checks
// that they are these).
RetailCityScene::RootParent cityStaticBatchesRootParent()
{
    RetailCityScene::RootParent root;
    root.absolute = retailSceneIdentity;
    root.changed = false;
    root.identity = false;
    return root;
}

} // namespace

struct CityStaticBatches::State {
    // City path: its own step-4 city (OG-138). Session-fed (OG-286): none; `grid` is the session's.
    std::unique_ptr<RetailBatchGrid> ownedGrid;
    RetailBatchGrid* grid = nullptr;
    bool sessionFed = false;
    std::vector<Batch> batches;
    size_t firstSurface = 0, endSurface = 0;
    uint32_t indexCapacity = 0;
    Summary summary;
    // City path only: the step-6 visibility arrays and their scene host.
    CityVisibilityHost host;
    std::unique_ptr<RetailVisibilityOctTree> tree;
    std::unique_ptr<RetailVisibilityPass> pass;
    // OG-378: City path only: the live city scene (GS3DStuff::load steps 3 and 4), the one owner of the city's
    // scene-node state on the switch-off path, and the CameraManager camera's stored +0x24 translation its root
    // walk reads (addCameraSceneNode 0x218a45 stores (0,0,0); RetailCameraNode).
    std::unique_ptr<RetailCityScene> scene;
    std::array<float, 3> cameraStored = RetailCameraNode{}.position;
    // world.roots.billboardNodes: the billboard roots the scene passed to draw() must have.
    std::vector<uint32_t> billboardRootNodes;
    // OG-144: one record per drawable billboard mesh node (not 'emty': render() filters those).
    struct BillboardMesh {
        uint32_t node = 0;
        std::shared_ptr<const CityMesh> mesh;  // owned copy: the CityAssets need not outlive the batches
        uint32_t firstVertex = 0;
        size_t firstSurface = 0, surfaceCount = 0;
        std::shared_ptr<CitySurfaceNode> renderNode;
        std::vector<bool> transparent;         // per surface: cityMaterialTransparent(mode)
    };
    std::vector<BillboardMesh> billboardMeshes;
    std::vector<int32_t> billboardMeshOf;      // graph node -> index into billboardMeshes, -1
    Frame frame;
};

CityStaticBatches::CityStaticBatches(const CityAssets& city, CityDrawData& draw, int32_t windowWidth)
    : state(std::make_unique<State>())
{
    auto& s = *state;
    // GS3DStuff::load steps 3 and 4 as RetailWorldSession's loadCityVisual / buildCity perform them
    // (world_session.cpp), on this path's own live scene (OG-378): loadCityPart per part, step 4's buildWorld
    // under the root, compileBatch's CleanParents of every registered node. The world is the one
    // retailVisibilityCityWorld exports (the same loadPart / buildWorld).
    s.scene = std::make_unique<RetailCityScene>(city);
    for (size_t part = 0; part < city.districts.size(); ++part) s.scene->loadPart(part);
    const auto world = s.scene->buildWorld(cityStaticBatchesRootParent());
    const auto stream = retailBatchCityStream(city, world, windowWidth);
    s.scene->detachCompiled(stream.registeredNodes);
    s.ownedGrid = std::make_unique<RetailBatchGrid>(stream.draws);
    s.grid = s.ownedGrid.get();
    s.tree = std::make_unique<RetailVisibilityOctTree>(world.roots.roots, 20);
    // updateVisibility state after load step 4: BuildRootNodes hid every root, SetVisibility(city,
    // true) showed the city subtree again, and the billboard roots it had moved stay hidden.
    auto& host = s.host;
    host.graph = world.graph;
    host.bulletManager = static_cast<uint32_t>(world.graph.size());
    host.detached.assign(world.graph.size(), 0);
    for (const auto node : stream.registeredNodes) host.detached.at(node) = 1;
    host.shown.assign(world.graph.size() + 1, 1);
    for (const auto node : world.roots.billboardNodes) host.shown.at(node) = 0;
    host.lights = world.lights;
    // Step 6: the visibility arrays over the step-4 tree.
    s.pass = std::make_unique<RetailVisibilityPass>(*s.tree);
    build(city, world, stream, *s.tree, draw);
}

CityStaticBatches::CityStaticBatches(const CityAssets& city, const RetailVisibilityWorld& world,
                                     const RetailBatchCityStream& stream, RetailBatchGrid& grid,
                                     const RetailVisibilityOctTree& tree, CityDrawData& draw)
    : state(std::make_unique<State>())
{
    // compileBatch appends one segment per batchable draw and drops the others (BATCH_GRID.md).
    if (grid.segments().size() + grid.droppedDraws().size() != stream.draws.size())
        throw std::invalid_argument("CityStaticBatches: the session's batch grid was not compiled from its batch stream.");
    if (world.meshBindings.size() != world.graph.size())
        throw std::invalid_argument("CityStaticBatches: the session's visibility world has no mesh binding per node.");
    auto& s = *state;
    s.grid = &grid;
    s.sessionFed = true;
    build(city, world, stream, tree, draw);
}

void CityStaticBatches::build(const CityAssets& city, const RetailVisibilityWorld& world,
                              const RetailBatchCityStream& stream, const RetailVisibilityOctTree& tree,
                              CityDrawData& draw)
{
    auto& s = *state;
    const auto& grid = *s.grid;
    auto& summary = s.summary;
    summary.streamDraws = stream.draws.size();
    summary.registeredNodes = stream.registeredNodes.size();
    summary.filteredNodes = stream.filteredGraphNodes.size();
    summary.filteredDraws = stream.filteredNodes;
    summary.textures = stream.textures.size();
    summary.batches = grid.batches().size();
    summary.opaqueBatches = grid.opaqueBatchCount();
    summary.segments = grid.segments().size();
    summary.droppedDraws = grid.droppedDraws().size();
    const auto textureName = [&](uint32_t id) -> std::string {
        if (!id) return {};
        const auto index = (id - 0x0A000000u) / 0x40u;
        if (id < 0x0A000000u || index >= stream.textures.size()) throw std::runtime_error("Unknown batch texture id.");
        return stream.textures[index];
    };
    const auto origin = std::make_shared<CitySurfaceNode>(CitySurfaceNode{{0, 0, 0}});
    s.firstSurface = draw.surfaces.size();
    for (uint32_t b = 0; b < grid.batches().size(); ++b) {
        const auto& batch = grid.batches()[b];
        const auto& buffer = batch.buffer;
        const auto& m = buffer.material;
        for (const auto& matrix : m.textureMatrix)
            if (matrix) throw std::runtime_error("Unsupported compiled batch texture matrix.");
        const auto mode = static_cast<CityMaterialMode>(m.type);
        if (!cityMaterialModeSupported(mode))
            throw std::runtime_error("Unsupported compiled batch material type " + std::to_string(m.type));
        // Vertex layout after quantizeComponents (BATCH_GRID.md "API contract for OG-138").
        if (!buffer.position.offset || buffer.position.type != 6)
            throw std::runtime_error("Compiled batch without float positions.");
        const auto first = static_cast<uint32_t>(draw.vertices.size());
        const auto count = buffer.vertexCount();
        const auto* bytes = buffer.vertices.data();
        const auto read = [&](const RetailBatchComponent& c, uint32_t k, size_t i, std::array<float, 2>& out) {
            const auto* at = bytes + size_t(k) * buffer.stride + *c.offset;
            if (c.type == 2) {
                int16_t v[2];
                std::memcpy(v, at, sizeof v);
                out = {float(v[0]) * buffer.texScale[i][0] + buffer.texBias[i][0],
                       float(v[1]) * buffer.texScale[i][1] + buffer.texBias[i][1]};
            } else if (c.type == 6) {
                std::memcpy(out.data(), at, sizeof out);
            } else {
                throw std::runtime_error("Unsupported compiled batch texture coordinate type.");
            }
        };
        for (uint32_t k = 0; k < count; ++k) {
            CityVertex vertex{};
            std::memcpy(vertex.position.data(), bytes + size_t(k) * buffer.stride + *buffer.position.offset, 12);
            if (buffer.color0.offset) {
                uint32_t word = 0;
                std::memcpy(&word, bytes + size_t(k) * buffer.stride + *buffer.color0.offset, 4);
                vertex.color = retailMaterialRgba(word);
            }
            if (buffer.tex[0].offset) read(buffer.tex[0], k, 0, vertex.uv);
            if (buffer.tex[1].offset) read(buffer.tex[1], k, 1, vertex.auxiliaryUv);
            // normal and reflectionNormal stay zero: the quantized normal slot is never written.
            draw.vertices.push_back(vertex);
        }
        summary.vertices += count;
        if (mode == CityMaterialMode::reflection || mode == CityMaterialMode::transparentReflection)
            ++summary.reflectionBatches;
        const bool twoStage = mode == CityMaterialMode::lightmap || mode == CityMaterialMode::reflection ||
                              mode == CityMaterialMode::transparentReflection;
        if (twoStage && m.texture[1] && !buffer.tex[1].offset) ++summary.missingSecondCoordinates;
        auto surface = cityBatchMaterialSurface(m, textureName);
        surface.primaryStreamPresent = buffer.color0.offset.has_value();
        // The grid node is a scene-root child at the origin; transparent registrations sort
        // with its position (BATCH_GRID.md).
        surface.node = origin;
        const auto capacity = static_cast<uint32_t>(batch.retainedIndices.size());
        s.batches.push_back({draw.surfaces.size(), first, s.indexCapacity, capacity, b < grid.opaqueBatchCount()});
        s.indexCapacity += capacity;
        draw.surfaces.push_back(std::move(surface));
    }
    s.endSurface = draw.surfaces.size();

    summary.octreeNodes = static_cast<size_t>(tree.nodeCount());
    summary.billboardRoots = world.billboardRoots.size();
    summary.customBillboards = static_cast<size_t>(std::count_if(
        world.billboardRoots.begin(), world.billboardRoots.end(), [](const auto& root) { return root.customBillboard; }));
    s.billboardRootNodes = world.roots.billboardNodes;

    // OG-144: billboard subtrees stay attached and dynamic. Each drawable mesh node gets its
    // own surfaces and a vertex range holding the mesh-local vertices; draw() poses them with
    // the stored AbsoluteTransformation the city scene's root walk left (OG-378).
    s.billboardMeshOf.assign(world.graph.size(), -1);
    std::function<void(uint32_t)> collect = [&](uint32_t node) {
        const auto& binding = world.meshBindings[node];
        if (binding.mesh && world.graph[node].type != retailSceneEmptyType) {
            const auto& mesh = *binding.mesh;
            State::BillboardMesh record;
            record.node = node;
            if (!mesh.rawBoundsCm) throw std::runtime_error("Billboard mesh without its SMesh box.");
            record.mesh = std::make_shared<const CityMesh>(mesh);
            record.firstVertex = static_cast<uint32_t>(draw.vertices.size());
            record.firstSurface = draw.surfaces.size();
            record.renderNode = std::make_shared<CitySurfaceNode>(
                CitySurfaceNode{{binding.absolute[12], binding.absolute[13], binding.absolute[14]}});
            for (size_t i = 0; i < mesh.positions.size(); ++i) {
                CityVertex vertex{mesh.positions[i], mesh.texCoords.empty() ? std::array<float, 2>{} : mesh.texCoords[i]};
                if (!mesh.colors.empty()) vertex.color = mesh.colors[i];
                if (!mesh.auxiliaryTexCoords.empty()) vertex.auxiliaryUv = mesh.auxiliaryTexCoords[i];
                if (!mesh.normals.empty()) {
                    vertex.normal = mesh.normals[i];
                    setReflectionNormal(vertex, mesh.normals[i], mesh.floatNormals ? 1.f : 0.f);
                }
                draw.vertices.push_back(vertex);
            }
            for (size_t i = 0; i < mesh.buffers.size(); ++i) {
                const auto material = resolveCityMaterial(city, *binding.scene, *binding.scene, *binding.geometry, mesh, i);
                const auto mode = citySurfaceMaterialMode(material, true);
                if (!cityMaterialModeSupported(mode))
                    throw std::runtime_error("Unsupported billboard material mode " +
                                             std::to_string(static_cast<uint32_t>(mode)));
                const bool alphaTest = mode == CityMaterialMode::alphaReference;
                CitySurface surface{static_cast<uint32_t>(draw.indices.size()),
                                    static_cast<uint32_t>(mesh.buffers[i].indices.size()), material.texture,
                                    {1, 1, 1, alphaTest ? 0.5f : 0.f}, 0, UINT32_MAX, false};
                surface.materialMode = mode;
                surface.material = material.state;
                surface.primaryStreamPresent = !mesh.colors.empty();
                surface.node = record.renderNode;
                surface.additionalTextures = material.additionalTextures;
                surface.textureTransforms = material.textureTransforms;
                record.transparent.push_back(cityMaterialTransparent(mode));
                for (const auto index : mesh.buffers[i].indices) draw.indices.push_back(record.firstVertex + index);
                draw.surfaces.push_back(std::move(surface));
            }
            record.surfaceCount = draw.surfaces.size() - record.firstSurface;
            summary.billboardVertices += mesh.positions.size();
            summary.billboardSurfaces += record.surfaceCount;
            s.billboardMeshOf[node] = static_cast<int32_t>(s.billboardMeshes.size());
            s.billboardMeshes.push_back(std::move(record));
        }
        for (const auto child : world.graph[node].children) collect(child);
    };
    for (const auto root : world.roots.billboardNodes) collect(root);
    summary.billboardMeshNodes = s.billboardMeshes.size();
    s.endSurface = draw.surfaces.size();
}

CityStaticBatches::~CityStaticBatches() = default;

const std::vector<CityStaticBatches::Batch>& CityStaticBatches::batches() const { return state->batches; }
size_t CityStaticBatches::firstSurface() const { return state->firstSurface; }
size_t CityStaticBatches::endSurface() const { return state->endSurface; }
uint32_t CityStaticBatches::indexCapacity() const { return state->indexCapacity; }
const CityStaticBatches::Summary& CityStaticBatches::summary() const { return state->summary; }
bool CityStaticBatches::sessionFed() const { return state->sessionFed; }

const RetailVisibilityHost& CityStaticBatches::cityVisibilityHost() const
{
    if (state->sessionFed)
        throw std::logic_error("CityStaticBatches: a session-fed instance has no City visibility host; the session's "
                               "is RetailWorldSession::visibilityHost() (K23).");
    return state->host;
}

const RetailCityScene& CityStaticBatches::cityScene() const
{
    if (state->sessionFed)
        throw std::logic_error("CityStaticBatches: a session-fed instance owns no city scene; the session's is "
                               "RetailWorldSession::cityScene() (OG-373).");
    return *state->scene;
}

const std::array<float, 3>& CityStaticBatches::cameraStoredPosition() const
{
    if (state->sessionFed)
        throw std::logic_error("CityStaticBatches: a session-fed instance walks no root; the session's camera +0x24 "
                               "is RetailWorldSessionBoundary::cameraAbsolute().");
    return state->cameraStored;
}

CitySurface cityBatchMaterialSurface(const RetailBatchMaterial& m, const std::function<std::string(uint32_t)>& textureName)
{
    const auto mode = static_cast<CityMaterialMode>(m.type);
    if (!cityMaterialModeSupported(mode))
        throw std::runtime_error("Unsupported SMaterial type " + std::to_string(m.type) + " for a city surface.");
    if (m.texture[2] || m.texture[3] || m.textureMatrix[2] || m.textureMatrix[3])
        throw std::logic_error("An SMaterial with layer 2 / 3 textures has no city surface stage.");
    CitySurface surface{0, 0, textureName(m.texture[0]),
                        {1, 1, 1, mode == CityMaterialMode::alphaReference ? 0.5f : 0.f}, 0, UINT32_MAX, false};
    surface.materialMode = mode;
    RetailMaterialState material;
    material.vertexColorControl = m.word0;
    material.flags = m.flags;
    material.ambient = m.ambient;
    material.emissive = m.emissive;
    material.specular = m.specular;
    material.diffuse = m.diffuse;
    material.dirtyFlags = m.dirty;
    surface.material = material;
    if (m.texture[1]) surface.additionalTextures = {textureName(m.texture[1])};
    for (size_t t = 0; t < 2; ++t) {
        if (!m.textureMatrix[t]) continue;
        // retailCityMeshMaterialWords' packing of a CityTextureTransform: rows 0..2 of columns 0 and 1.
        const auto& a = m.textureMatrix[t]->m;
        if (a[2] != 0 || a[3] != 0 || a[6] != 0 || a[7] != 0 || a[10] != 1 || a[11] != 0 || a[12] != 0 ||
            a[13] != 0 || a[14] != 0 || a[15] != 1)
            throw std::logic_error("An SMaterial texture matrix beyond the 2D texture transform of a city surface.");
        surface.textureTransforms[t] = {a[0], a[4], a[8], a[1], a[5], a[9]};
    }
    return surface;
}

std::optional<CityStaticBatches::BillboardMeshRange> CityStaticBatches::billboardMesh(uint32_t node) const
{
    const auto& s = *state;
    if (node >= s.billboardMeshOf.size() || s.billboardMeshOf[node] < 0) return std::nullopt;
    const auto& record = s.billboardMeshes[static_cast<size_t>(s.billboardMeshOf[node])];
    return BillboardMeshRange{record.mesh.get(), record.firstVertex, record.firstSurface, record.surfaceCount};
}

void poseCityBillboardMesh(const CityMesh& mesh, const std::array<float, 16>& absolute, CityVertex* vertices)
{
    const auto transform = affine(absolute);
    const auto normals = normalTransform(transform);
    for (size_t i = 0; i < mesh.positions.size(); ++i) {
        auto& v = vertices[i];
        v.position = point(transform, mesh.positions[i]);
        if (!mesh.normals.empty()) {
            v.normal = direction(normals, mesh.normals[i]);
            setReflectionNormal(v, direction(transform, mesh.normals[i]), mesh.floatNormals ? 1.f : 0.f);
        }
    }
}

const CityStaticBatches::Frame& CityStaticBatches::update(const RetailVisibilityCamera& camera, uint32_t tick,
                                                          uint32_t elapsedMs, CityVertex* vertices)
{
    auto& s = *state;
    if (s.sessionFed)
        throw std::logic_error("CityStaticBatches::update on a session-fed instance: GS3DStuff::updateVisibility "
                               "0x2dd7e1 is the session's (RetailWorldSession::updateVisibility); draw its frame "
                               "with draw().");
    // GS3DStuff::update: updateVisibility with the camera's view-frustum box.
    const auto& visibility = s.pass->update(s.host, retailVisibilityFrustum(camera).boundingBox, elapsedMs);
    // OG-378: Application::_Draw's CCustomSceneManager::update root walk, its billboard-root children in the
    // root's Children order (BuildRootNodes'): CustomBillboardSceneNode::OnAnimate 0x2f800d (or a DefaultFactory
    // root's ISceneNode::OnAnimate 0x273335) on the live scene, IsVisible below the root from updateVisibility's
    // host. A visible one reads CameraManager::getInstance()->getCamera() (0x2f8058): getAbsolutePosition (vt+0xb8,
    // ISceneNode 0x273b3d: the camera's stored +0x24 translation, which the camera's own OnAnimate stores after the
    // billboard roots) and getTarget (vt+0x11c, CCameraSceneNode 0x25627d: +0x150, live).
    const auto root = cityStaticBatchesRootParent();
    const auto view = [&] {
        RetailCityScene::BillboardCamera result;
        result.position = s.cameraStored;
        result.target = camera.target;
        return result;
    };
    for (size_t i = 0; i < s.scene->billboardRootCount(); ++i)
        s.scene->animateBillboardRoot(i, tick, root, s.host, view);
    // The camera's ISceneNode::OnAnimate 0x273335 (a later root child): updateAbsolutePosition stores
    // mult34(root absolute, relative); the root's identity absolute (byte clear) keeps the translation.
    s.cameraStored = camera.position;
    return draw(visibility, *s.scene, camera, tick, vertices);
}

const CityStaticBatches::Frame& CityStaticBatches::draw(const RetailVisibilityFrame& visibility,
                                                        const RetailCityScene& scene,
                                                        const RetailVisibilityCamera& camera, uint32_t tick,
                                                        CityVertex* vertices)
{
    auto& s = *state;
    if (scene.billboardRootCount() != s.billboardRootNodes.size())
        throw std::invalid_argument("CityStaticBatches::draw: the city scene is not the one this world was exported from.");
    for (size_t i = 0; i < s.billboardRootNodes.size(); ++i)
        if (scene.billboardRootNode(i) != s.billboardRootNodes[i])
            throw std::invalid_argument("CityStaticBatches::draw: the city scene is not the one this world was exported from.");
    const auto frustum = retailVisibilityFrustum(camera);
    // OG-378: drawAll runs no OnAnimate: the scene's root walk (CCustomSceneManager::update) already ran
    // CustomBillboardSceneNode::OnAnimate on every billboard root. Count the CustomBillboardSceneNodes it showed.
    size_t animated = 0;
    for (size_t i = 0; i < scene.billboardRootCount(); ++i)
        if (const auto* billboard = scene.customBillboard(i); billboard && billboard->visible()) ++animated;
    const auto& batches = s.grid->frame(frustum, tick);
    s.frame.batches = &batches;
    s.frame.visibility = &visibility;
    s.frame.drawListDigest = retailBatchFrameDigest(batches);
    s.frame.renderableDigest = cityRenderableDigest(visibility.renderables);
    s.frame.animatedBillboards = animated;
    // OnRegisterSceneNode of the renderables after the grid node: every billboard mesh node
    // the pass returned (it set them visible) registers each buffer unless isCulled
    // (EAC_FRUSTUM_BOX: SViewFrustum::intersects with the transformed mesh box).
    s.frame.billboardDraws.clear();
    s.frame.posedVertices.clear();
    // OG-383: billboardDigest hashes, per registered billboard mesh node in registration order, the node, its
    // stored AbsoluteTransformation (16 float words), its posed vertices (when `vertices` is given) and its draws.
    uint64_t billboardDigest = 0xcbf29ce484222325ull;
    for (const auto& entry : visibility.renderables) {
        if (!entry || *entry >= s.billboardMeshOf.size() || s.billboardMeshOf[*entry] < 0) continue;
        auto& record = s.billboardMeshes[static_cast<size_t>(s.billboardMeshOf[*entry])];
        // The node's stored AbsoluteTransformation (+0x24) as the scene's walk left it
        // (getTransformedBoundingBox, render's setTransform(ETS_WORLD)).
        const auto stored = scene.exportedNode(record.node).absolute;
        if (!stored)
            throw std::logic_error("CColladaMeshSceneNode::OnRegisterSceneNode of billboard mesh node " +
                                   std::to_string(record.node) + ": its stored AbsoluteTransformation is not "
                                   "determined by the city scene model (RetailCityScene).");
        const auto& A = *stored;
        if (!record.mesh->rawBoundsCm) throw std::runtime_error("Billboard mesh without its SMesh box.");
        const auto box = retailSceneTransformBoxEx(A, *record.mesh->rawBoundsCm);
        if (!retailBatchFrustumIntersects(frustum, {box[0], box[1]})) continue;
        cityDigestBytes(billboardDigest, &record.node, sizeof record.node);
        cityDigestBytes(billboardDigest, A.data(), sizeof(float) * A.size());
        if (vertices) {
            poseCityBillboardMesh(*record.mesh, A, vertices + record.firstVertex);
            s.frame.posedVertices.push_back({record.firstVertex, static_cast<uint32_t>(record.mesh->positions.size())});
            // The words the pose writes: position, normal and reflectionNormal.
            for (size_t i = 0; i < record.mesh->positions.size(); ++i) {
                const auto& v = vertices[record.firstVertex + i];
                cityDigestBytes(billboardDigest, v.position.data(), sizeof v.position);
                cityDigestBytes(billboardDigest, v.normal.data(), sizeof v.normal);
                cityDigestBytes(billboardDigest, v.reflectionNormal.data(), sizeof v.reflectionNormal);
            }
        }
        record.renderNode->origin = {A[12], A[13], A[14]};
        for (size_t k = 0; k < record.surfaceCount; ++k) {
            const auto surface = record.firstSurface + k;
            s.frame.billboardDraws.push_back({surface, record.transparent[k]});
            const uint64_t surfaceWord = surface;
            const uint8_t transparentByte = record.transparent[k] ? 1 : 0;
            cityDigestBytes(billboardDigest, &surfaceWord, sizeof surfaceWord);
            cityDigestBytes(billboardDigest, &transparentByte, sizeof transparentByte);
        }
    }
    s.frame.billboardDigest = billboardDigest;
    return s.frame;
}


// ---------------------------------------------------------------------------
// OG-148: the original CameraManager as the production camera (CAMERA.md, "Production
// integration"). CityCameraHost answers RetailCameraHost from the production poses.
CityCameraWorld::CityCameraWorld() = default;
CityCameraWorld::~CityCameraWorld() = default;
CityCameraWorld::CityCameraWorld(CityCameraWorld&&) noexcept = default;
CityCameraWorld& CityCameraWorld::operator=(CityCameraWorld&&) noexcept = default;

namespace {
const CityActor* cameraActorNamed(const CityOpening& opening, std::string_view name)
{
    const auto found = std::find_if(opening.actors.begin(), opening.actors.end(),
                                    [&](const CityActor& actor) { return actor.name == name; });
    return found == opening.actors.end() ? nullptr : &*found;
}

// Character +0x9c is the retained animation root sample (Bip01 height); the production keeps
// Bip01 inside the skeleton above a floor placement, so the sample is the Bip01 world height of
// the clip above the placement. Models without Bip01 have none (0).
float cameraClipRootHeight(const CityActor& actor, const CityAnimationClip* clip, double timeMs, float yaw)
{
    if (!clip || clip->durationMs == 0) return 0;
    const auto root = std::find_if(actor.model.nodes.begin(), actor.model.nodes.end(),
                                   [](const CityNode& node) { return node.name == "Bip01-node"; });
    if (root == actor.model.nodes.end()) return 0;
    const auto transforms = animatedSkeleton(actor.model, *clip, std::fmod(timeMs, double(clip->durationMs)), false);
    const auto world = placementTransform({}, authoredPoseRotation(actor.rotationDegrees), actor.scale, yaw);
    return point(world, transforms.at(static_cast<size_t>(root - actor.model.nodes.begin()))[3])[2];
}

float cameraOpponentRootHeight(const CityActor* actor, const CityFightOpponent& opponent)
{
    if (!actor) return 0;
    const CityAnimationClip* clip = nullptr;
    double time = opponent.pose.clipTimeMs;
    if (const auto melee = cityMeleeClip(*actor, opponent.melee); melee.first) {
        std::tie(clip, time) = melee; // OG-415: the melee AI's clock
    } else if (opponent.pose.walking && actor->pursuitWalk) {
        clip = &*actor->pursuitWalk;
    } else if (actor->fightIdle) {
        clip = &*actor->fightIdle;
    }
    return cameraClipRootHeight(*actor, clip, time, opponent.pose.yaw);
}

// OG-680: the player Character's scene transform while he leaves the car. PlayerTest::stopDriving 0x304701 places him at the
// seat (positionInVehicle 0x2f4a79) and turns him to the car (0x3047b4) before updateCarInteraction case 6 calls
// _SetTarget -> CameraManager::enterMode(0, player, 0.3) 0x30133e, whose FollowCamera::init fixes the transition's end from
// that position; the exit clip's root motion then moves him out. CityPlayback::player keeps the place where he got in
// until drive() starts the exit and the place beside the door from then on, so the camera reads the drawn place here.
std::optional<Transform> cityCameraSeatedPlayer(const CityOpening& opening, const CityPlayback& playback)
{
    if (!playback.player || !playback.vehicle || !opening.vehicleActor || !opening.vehicleCharacterClips) return std::nullopt;
    const auto& vehicle = *playback.vehicle;
    const bool exiting = vehicle.doorAction && vehicle.doorAction->exiting;
    if (!exiting && (vehicle.doorAction || !vehicle.occupied)) return std::nullopt;
    auto pose = vehicle;
    if (!exiting) pose.doorAction = CityVehiclePose::DoorAction{vehicle.buttonExitSide.value_or(0), true, 0};
    const auto& clip = (*opening.vehicleCharacterClips)[pose.doorAction->side].exit;
    auto world = vehicleCharacterTransform(openingPlayer(opening), opening.actors.at(*opening.vehicleActor), pose,
                                           (*opening.vehicleCharacterClips)[pose.doorAction->side], clip);
    const auto root = std::find_if(clip.channels.begin(), clip.channels.end(), [](const CityAnimationChannel& channel) {
        return channel.transform == CityAnimationTransform::translation && channel.target == "Bip01-node";
    });
    if (root != clip.channels.end()) {
        const auto first = sample(*root, 0, clip.durationMs);
        const auto now = sample(*root, std::min(pose.doorAction->elapsedMs, double(clip.durationMs)), clip.durationMs);
        const auto moved = direction(world, {now[0] - first[0], now[1] - first[1], 0});
        for (size_t i = 0; i < 2; ++i) world[3][i] += moved[i];
    }
    return world;
}

class CityCameraHost final : public RetailCameraHost {
public:
    CityCameraHost(CityCameraWorld& world, const CityCameraScene& scene) : world(world), scene(scene) {}

    RetailCameraVector position(RetailCameraObject object) override
    {
        const auto& playback = scene.playback;
        if (object == CityCameraWorld::player) {
            auto at = playback.player ? playback.player->position : openingPlayer(scene.opening).position;
            if (const auto seat = cityCameraSeatedPlayer(scene.opening, playback)) at = {(*seat)[3][0], (*seat)[3][1], (*seat)[3][2]};
            at[2] += cityPlayerRootHeight(scene.opening, playback);
            return at;
        }
        if (object == CityCameraWorld::vehicle) return car().position;
        if (object == CityCameraWorld::payphonePursuer) {
            if (!playback.payphonePursuer) throw std::logic_error("Camera target: no payphone pursuer pose.");
            auto at = playback.payphonePursuer->position;
            if (playback.payphoneAttack)
                if (const auto* actor = cameraActorNamed(scene.opening, playback.payphoneAttack->attacker)) {
                    CityFightOpponent view;
                    view.pose = *playback.payphonePursuer;
                    view.melee = playback.payphoneMelee;
                    at[2] += cameraOpponentRootHeight(actor, view);
                }
            return at;
        }
        const auto target = opponent(object);
        auto at = target.second->pose.position;
        at[2] += cameraOpponentRootHeight(cameraActorNamed(scene.opening, *target.first), *target.second);
        return at;
    }
    // LevelObject GetRight/GetFront: the negated columns 0 and 1 of the scene node's absolute
    // matrix (ACTOR_HEADING.md); production placements build that matrix with placementTransform.
    RetailCameraVector front(RetailCameraObject object) override { return negate(transform(object)[1]); }
    RetailCameraVector right(RetailCameraObject object) override { return negate(transform(object)[0]); }
    bool hasSceneNode(RetailCameraObject object) override
    {
        return object != CityCameraWorld::vehicle || scene.playback.vehicle.has_value();
    }
    RetailCameraVector sceneNodeZAxis(RetailCameraObject object) override { return transform(object)[2]; }
    float heightAboveGround(RetailCameraObject object) override
    {
        if (object == CityCameraWorld::player) return cityPlayerRootHeight(scene.opening, scene.playback);
        return position(object)[2] - floor(object);
    }
    RetailCameraVector cameraOffset(RetailCameraObject object) override
    {
        requirePlayer(object, "Character::getCameraOffset");
        return scene.playback.playerCameraOffset;
    }
    void setCameraOffset(RetailCameraObject object, const RetailCameraVector& offset) override
    {
        requirePlayer(object, "Character::setCameraOffset");
        scene.playback.playerCameraOffset = offset;
    }
    // The FollowCamera's PhysicAttributes::GetHeight: the production ground under the point
    // (CityTerrain::groundContact, the player's walking surface); without ground, the owner floor.
    float followPhysicsHeight(RetailCameraObject owner, const RetailCameraVector& at) override
    {
        const auto& player = scene.playback.player;
        if (const auto hit = scene.terrain.groundContact(at, player ? player->groundTriangle : std::nullopt))
            return hit->height;
        return floor(owner);
    }
    RetailCameraObject playerTarget(RetailCameraObject object) override
    {
        requirePlayer(object, "PlayerTest::_GetTarget");
        const auto& playback = scene.playback;
        if (playback.locoLockTarget && playback.locoOpponents.count(*playback.locoLockTarget)) {
            auto& names = world.lockTargets;
            auto found = std::find(names.begin(), names.end(), *playback.locoLockTarget);
            if (found == names.end()) found = names.insert(names.end(), *playback.locoLockTarget);
            return CityCameraWorld::lockTargetBase + static_cast<RetailCameraObject>(found - names.begin());
        }
        if (scene.payphoneTargetLocked && playback.payphonePursuer) return CityCameraWorld::payphonePursuer;
        return retailCameraNull;
    }
    // Vehicle::getVelDirec 0x311cdd: the velocity's sign along GetFront above 0.00001 m/s. The
    // production car moves only along its heading (speed in cm/s), so 2 (lateral) never occurs.
    int32_t velocityDirection(RetailCameraObject object) override
    {
        requireVehicle(object);
        const float metres = car().speed / 100.f;
        if (std::abs(metres) <= 0.00001f) return 0;
        return metres > 0 ? 1 : 3;
    }
    // Vehicle::GetSpeed 0x307ba5 (cityVehicleGetSpeed).
    float speed(RetailCameraObject object) override
    {
        requireVehicle(object);
        return cityVehicleGetSpeed(car());
    }
    // Vehicle +0x50/+0x44: _setYaw rotates (-1,0,0) and (0,-1,0) by the body yaw, which are
    // GetRight and GetFront of the unrolled heading (VEHICLE.md, retail_vehicle setYaw).
    RetailCameraVector basisX(RetailCameraObject object) override
    {
        requireVehicle(object);
        const auto yaw = car().yaw * radians;
        return {-std::cos(yaw), -std::sin(yaw), 0};
    }
    RetailCameraVector basisY(RetailCameraObject object) override
    {
        requireVehicle(object);
        const auto yaw = car().yaw * radians;
        return {std::sin(yaw), -std::cos(yaw), 0};
    }
    // Vehicle::Load: +0x3a4..+0x3b4 = Structs::Vehicle +164, +152, +100, +144, +140 (city_assets
    // CityVehicleCamera decodes the same words).
    RetailCameraVehicleSettings vehicleSettings(RetailCameraObject object) override
    {
        requireVehicle(object);
        const auto& offsets = vehicleActor().vehicleCamera.value_or(defaultVehicleCamera);
        RetailCameraVehicleSettings settings;
        settings.minDistance = static_cast<int32_t>(offsets.minimumSetback);
        settings.sideDistance = static_cast<int32_t>(offsets.setback);
        settings.positionHeight = static_cast<int32_t>(offsets.eyeHeight);
        settings.lookHeight = static_cast<int32_t>(offsets.targetHeight);
        settings.lookAhead = static_cast<int32_t>(offsets.targetForward);
        return settings;
    }
    void vehicleCameraEnter(RetailCameraObject object) override
    {
        requireVehicle(object);
        ++world.vehicleCameraEnters;
    }
    // OG-504: FPSCamera (mode 4), entered by CControlManager::enterSniping 0x32d299 (the player's sniper). Its owner
    // is the player (enterSniping passes PlayerTest::GetPlayer() + 4).
    void fpsEnter(RetailCameraObject object) override
    {
        requirePlayer(object, "FPSCamera::enter 0x333f71");
        scene.playback.fpsEnter(scene.opening, scene.terrain, scene.payphoneTargetLocked);
    }
    void fpsExit(RetailCameraObject object) override
    {
        requirePlayer(object, "FPSCamera::exit 0x3340c1");
        scene.playback.fpsExit(scene.opening, scene.terrain);
    }
    // MenuManager::consumedCursors 0x2e45a5 and FPSCamera::updateTouchInputs' TouchScreenBase list: the renderer's
    // (CityCameraWorld::menuConsumedCursors / touchPoints, the OG-508 device screen's 569x320 points).
    bool menuConsumedCursors() override
    {
        if (!world.menuConsumedCursors) unboundFps("MenuManager::consumedCursors (FPSCamera::updateTouchInputs)");
        return world.menuConsumedCursors();
    }
    std::vector<RetailCameraTouchPoint> touchPoints() override
    {
        if (!world.touchPoints) unboundFps("TouchScreenBase::getTouchIDList (FPSCamera::updateTouchInputs)");
        return world.touchPoints();
    }
    void rotatePlayer(float angle) override { scene.playback.rotatePlayer(scene.opening, angle); } // FPSCamera::scroll
    void setListener(const RetailCameraVector& at, const RetailCameraVector& lookAt,
                     const RetailCameraVector& up) override
    {
        world.listenerPosition = at;
        world.listenerLookAt = lookAt;
        world.listenerUp = up;
    }
    int32_t lrand48() override
    {
        if (!world.random)
            throw std::logic_error("CameraManager::update 0x00332771 lrand48 (0x33283c): no application lrand48 stream "
                                   "is bound to CityCameraWorld::random.");
        return world.random->lrand48();
    }
    float cameraShakeTimer() override { return scene.playback.cameraShakeTimer; }
    void setCameraShakeTimer(float value) override { scene.playback.cameraShakeTimer = value; }

private:
    CityCameraWorld& world;
    const CityCameraScene& scene;

    static Vec3 negate(const Vec3& v) { return {-v[0], -v[1], -v[2]}; }
    [[noreturn]] static void unboundFps(const char* what)
    {
        throw std::logic_error(std::string("Unbound camera host: ") + what + " (no production FPSCamera)");
    }
    static void requirePlayer(RetailCameraObject object, const char* what)
    {
        if (object != CityCameraWorld::player)
            throw std::logic_error(std::string(what) + " on a camera object that is not the player Character.");
    }
    static void requireVehicle(RetailCameraObject object)
    {
        if (object != CityCameraWorld::vehicle)
            throw std::logic_error("Vehicle camera host call on an object that is not the player car.");
    }
    const CityVehiclePose& car() const
    {
        if (!scene.playback.vehicle) throw std::logic_error("Vehicle camera without a production car.");
        return *scene.playback.vehicle;
    }
    const CityActor& vehicleActor() const
    {
        if (!scene.opening.vehicleActor) throw std::logic_error("Vehicle camera without a vehicle actor.");
        return scene.opening.actors.at(*scene.opening.vehicleActor);
    }
    std::pair<const std::string*, const CityFightOpponent*> opponent(RetailCameraObject object) const
    {
        const auto index = object - CityCameraWorld::lockTargetBase;
        if (object < CityCameraWorld::lockTargetBase || static_cast<size_t>(index) >= world.lockTargets.size())
            throw std::logic_error("Unknown camera object " + std::to_string(object));
        const auto& name = world.lockTargets[static_cast<size_t>(index)];
        const auto found = scene.playback.locoOpponents.find(name);
        if (found == scene.playback.locoOpponents.end())
            throw std::logic_error("Camera lock target " + name + " no longer exists.");
        return {&found->first, &found->second};
    }
    float floor(RetailCameraObject object) const
    {
        const auto& playback = scene.playback;
        if (object == CityCameraWorld::player) {
            if (const auto seat = cityCameraSeatedPlayer(scene.opening, playback)) return (*seat)[3][2];
            return playback.player ? playback.player->position[2] : openingPlayer(scene.opening).position[2];
        }
        if (object == CityCameraWorld::vehicle) return car().position[2];
        if (object == CityCameraWorld::payphonePursuer && playback.payphonePursuer)
            return playback.payphonePursuer->position[2];
        return opponent(object).second->pose.position[2];
    }
    Transform transform(RetailCameraObject object) const
    {
        const auto& playback = scene.playback;
        if (object == CityCameraWorld::player) {
            const auto& actor = openingPlayer(scene.opening);
            if (const auto seat = cityCameraSeatedPlayer(scene.opening, playback)) return *seat;
            return actorTransform(actor, playback.player ? &*playback.player : nullptr);
        }
        if (object == CityCameraWorld::vehicle) return vehicleTransform(vehicleActor(), car());
        const CityPlayerPose* pose = nullptr;
        const CityActor* actor = nullptr;
        if (object == CityCameraWorld::payphonePursuer) {
            if (!playback.payphonePursuer) throw std::logic_error("Camera target: no payphone pursuer pose.");
            pose = &*playback.payphonePursuer;
            if (playback.payphoneAttack) actor = cameraActorNamed(scene.opening, playback.payphoneAttack->attacker);
        } else {
            const auto target = opponent(object);
            pose = &target.second->pose;
            actor = cameraActorNamed(scene.opening, *target.first);
        }
        const Vec3 unit{1, 1, 1};
        return placementTransform(pose->position, actor ? authoredPoseRotation(actor->rotationDegrees) : Vec3{},
                                  actor ? actor->scale : unit, pose->yaw);
    }
};

RetailSceneCamera sceneCameraFrom(const CityCamera& shot)
{
    // SceneCamera::Load 0x334fe9: the LevelObject position (the record's int position words) and
    // the int look-at words +0x58/+0x5c/+0x60 as floats. city_assets decodes both from those words.
    std::array<int32_t, 3> words{};
    for (size_t axis = 0; axis < 3; ++axis) words[axis] = static_cast<int32_t>(shot.target[axis]);
    return RetailSceneCamera::load(shot.eye, words);
}
} // namespace

float cityPlayerRootHeight(const CityOpening& opening, const CityPlayback& playback)
{
    const auto& actor = openingPlayer(opening);
    const CityAnimationClip* clip = nullptr;
    double time = 0;
    float yaw = authoredPoseYaw(actor.rotationDegrees[2]);
    if (playback.player) {
        const auto& pose = *playback.player;
        yaw = pose.yaw;
        time = pose.clipTimeMs;
        if (cityPlayerCombatClip(actor, playback).first) {
            std::tie(clip, time) = cityPlayerCombatClip(actor, playback); // OG-453, OG-457: the clock's clip
        } else if (const auto* own = cityPlayerOwnClip(playback, actor, pose.walking)) {
            clip = own; // OG-498: a carried two-handed gun's run 189 / idle 166
        } else if (pose.walking) {
            clip = &opening.run;
        }
    }
    if (!clip && !actor.animations.empty()) clip = &actor.animations.back().loop;
    return cameraClipRootHeight(actor, clip, time, yaw);
}

void cityCameraLoad(CityCameraWorld& world, const CityCameraScene& scene, bool inCinematic)
{
    world.manager.node.setFarValue(9000.0f);  // GS3DStuff::load step 5 (literal 0x2e01b8); no projection owner here
    cityCameraEnterMode(world, scene, 0, CityCameraWorld::player, 0.0f, 0);  // step 11
    world.manager.setTouchScreenInputs(!inCinematic);                          // step 13
}

void cityCameraEnterMode(CityCameraWorld& world, const CityCameraScene& scene, int32_t mode,
                         RetailCameraObject target, float seconds, int32_t flags)
{
    CityCameraHost host(world, scene);
    world.manager.enterMode(host, mode, target, seconds, flags);
}

void cityCameraGoToSide(CityCameraWorld& world, const CityCameraScene& scene, bool left)
{
    CityCameraHost host(world, scene);
    world.manager.goToSide(host, left);
}

void cityCameraGoBehind(CityCameraWorld& world, const CityCameraScene& scene, RetailCameraObject object)
{
    CityCameraHost host(world, scene);
    world.manager.goBehind(host, object);
}

void cityCameraSceneShot(CityCameraWorld& world, const CityCameraScene& scene, const CityCamera& shot,
                         int32_t transitionMs, bool skipped)
{
    world.manager.setSceneCamera(sceneCameraFrom(shot));
    cityCameraEnterMode(world, scene, 3, retailCameraNull, skipped ? 0.0f : transitionMs / 1000.0f, 0);
    world.manager.setTouchScreenInputs(false);
}

void cityCameraDefault(CityCameraWorld& world, const CityCameraScene& scene, int32_t transitionMs)
{
    world.manager.setSceneCamera(std::nullopt);
    const auto& car = scene.playback.vehicle;
    if (car && car->occupied && !car->exploded)
        cityCameraEnterMode(world, scene, 2, CityCameraWorld::vehicle, 0.1f, 0);
    else
        cityCameraEnterMode(world, scene, 0, CityCameraWorld::player, transitionMs / 1000.0f, 0);
    world.manager.setTouchScreenInputs(true);
}

void cityCameraTrackTarget(CityCameraWorld& world, const CityCameraScene& scene, uint32_t)
{
    CityCameraHost host(world, scene);
    const auto target = host.playerTarget(CityCameraWorld::player);
    if (target == world.reportedTarget) return;
    world.reportedTarget = target;
    if (target != retailCameraNull)
        world.manager.enterMode(host, 1, CityCameraWorld::player, 0.3f, 0);   // _SetTarget(t, true)
    else if (world.manager.mode == 1)
        world.manager.enterMode(host, 0, CityCameraWorld::player, 0.3f, 0);   // _SetTarget(0, false)
}

void cityCameraUpdate(CityCameraWorld& world, const CityCameraScene& scene, double elapsedMs)
{
    CityCameraHost host(world, scene);
    // A production script can remove the car outright while the vehicle camera still follows it
    // (the original disables the Vehicle, whose Update calls enterMode(0, player, 0.3)).
    if (world.manager.currentKind == RetailCameraKind::vehicle && !scene.playback.vehicle)
        world.manager.enterMode(host, 0, CityCameraWorld::player, 0.3f, 0);
    world.manager.update(host, static_cast<float>(std::max(elapsedMs, 0.)));
    ++world.updates;
}

void cityCameraTouch(CityCameraWorld& world, std::array<float, 2> drag, uint32_t realTimeMs,
                     bool menuConsumedCursors, bool inCinematic, std::optional<std::array<int16_t, 2>> point)
{
    RetailCameraTouchInput input;
    input.id = 0;
    input.menuConsumedCursors = menuConsumedCursors;
    input.inCinematic = inCinematic;
    input.realTime = realTimeMs;
    const auto clampShort = [](float value) {
        return static_cast<int16_t>(std::clamp<long>(std::lround(value), -32768L, 32767L));
    };
    input.displacementX = clampShort(drag[0]);
    input.displacementY = clampShort(drag[1]);
    if (point) input.touchPoint = RetailCameraTouchPoint{(*point)[0], (*point)[1]};
    world.manager.processTouch(input);
}

RetailCameraReleaseAction cityCameraRelease(CityCameraWorld& world, const CityCameraScene& scene,
                                            uint32_t realTimeMs, bool menuConsumedCursors, bool inCinematic,
                                            uint32_t flags240)
{
    RetailCameraReleaseInput input;
    input.menuConsumedCursors = menuConsumedCursors;
    input.inCinematic = inCinematic;
    input.realTime = realTimeMs;
    const auto action = world.manager.processTouchRelease(input);
    if (action == RetailCameraReleaseAction::doubleTap) cityCameraDoubleTap(world, scene, flags240);
    return action;
}

// PlayerTest::_SetTarget(0, true) from the camera's touch release: the player target is cleared (the caller also
// drops the payphone attacker's lock), and the camera returns to follow in mode 1 or when flags240 & 0xfe is clear.
static void clearCityPlayerTarget(CityCameraWorld& world, const CityCameraScene& scene, CityCameraHost& host,
                                  uint32_t flags240)
{
    scene.playback.locoLockTarget.reset();
    world.reportedTarget = retailCameraNull;
    if (world.manager.mode == 1 || !(flags240 & 0xfeu))
        world.manager.enterMode(host, 0, CityCameraWorld::player, 0.3f, 0);
}

void cityCameraDoubleTap(CityCameraWorld& world, const CityCameraScene& scene, uint32_t flags240)
{
    CityCameraHost host(world, scene);
    auto& manager = world.manager;
    if (manager.mode == 2) {
        // Lock::setTarget(0): the production has no Lock billboard. A stationary car recentres.
        if (host.velocityDirection(CityCameraWorld::vehicle) == 0)
            manager.enterMode(host, 2, CityCameraWorld::vehicle, 0.3f, 0);
        return;
    }
    clearCityPlayerTarget(world, scene, host, flags240);
}

CityCameraTap cityCameraTap(CityCameraWorld& world, const CityCameraScene& scene, uint32_t flags240,
                            const CityCinematicPlacement* payphoneLock)
{
    auto& manager = world.manager;
    auto& playback = scene.playback;
    // tappedTarget has no side effect, so the mode tests come first here: Lock::setTarget(hit) in a car (0x3331ea)
    // has no production Lock, and with a camera target other than the player (0x33317a) only the tap time is kept.
    if (manager.mode == 2 || manager.target != CityCameraWorld::player) return {};
    if (!playback.viewFrustum)
        throw std::logic_error("CameraManager::tappedTarget 0x332f95: CityPlayback has no camera view frustum.");
    // tappedTarget(this + 0x9c, ...): getRayFromScreenCoordinates(touchPoint, getCamera()) over the device viewport
    // (OG-508: the device screen, 569 x 320 at the default; retail_device_screen.h). The camera position argument is
    // unused (r2 is overwritten at 0x332fa4).
    const auto& screen = retailProcessDeviceScreen();
    const auto ray = retailVisibilityRayFromScreen(*playback.viewFrustum, manager.touchPoint[0], manager.touchPoint[1],
                                                   screen.width, screen.height);
    const auto hit = playback.tappedTarget(scene.opening, ray, flags240, payphoneLock);
    // PlayerTest::_GetTarget: the loco lock, else the payphone attacker's lock.
    std::optional<std::string> current;
    if (playback.locoLockTarget && playback.locoOpponents.count(*playback.locoLockTarget))
        current = playback.locoLockTarget;
    else if (scene.payphoneTargetLocked)
        current = playback.payphoneAttack ? playback.payphoneAttack->attacker
                                          : payphoneLock ? payphoneLock->actor : std::string();
    CityCameraHost host(world, scene);
    // 0x33317c: a miss lets an existing target go (0x3331f8); 0x333188: the target tapped again is let go.
    if (!hit || hit == current) {
        if (!hit && !current) return {};
        clearCityPlayerTarget(world, scene, host, flags240);
        return {CityCameraTapAction::released, std::nullopt};
    }
    // 0x333194: PlayerTest::_SetTarget(hit, true), which ends in Character::goToCombatIdle (0x3012c4, OG-453).
    if (playback.locoOpponents.count(*hit)) playback.locoLockTarget = *hit;
    else playback.locoLockTarget.reset(); // the payphone attacker: the caller holds that lock
    playback.playerGoToCombatIdle(scene.opening, scene.terrain);
    return {CityCameraTapAction::locked, hit};
}

void cityCameraFingerFrameStart(CityCameraFinger& finger, uint32_t touchSequence)
{
    if (!std::exchange(finger.open, false)) finger.closedSequence = finger.frameSequence;
    finger.frameSequence = touchSequence;
}

void cityCameraFingerFrame(CityCameraWorld& world, CityCameraFinger& finger, const CityCameraFingerInput& input,
                           const CityOpening& opening, const CityTerrain& terrain, CityPlayback& playback,
                           bool& payphoneTargetLocked, const CityCinematicPlacement* payphoneLock, bool inCinematic,
                           bool blocked, uint32_t flags240)
{
    // GSBlockingTutorial is a pushed GameState: StateMachine::update 0x2d6368 updates only the top state, so GSGameplay's
    // CHudManager takes no touch under the caption; a cinematic's CameraManager takes none either (processTouch
    // 0x332c1a / processTouchRelease return under ScriptManager::isInCinematic), and a cinematic frame's
    // ScriptManager::update clears the touch screen (checkScreenPress 0x33f4c9 from 0x33f8fa, unless a touch began on
    // the skip button), so a cinematic frame closes too.
    finger.open = !inCinematic && !blocked;
    const auto accepted = [&](uint32_t sequence) { return finger.open && sequence > finger.closedSequence; };
    const auto scene = [&] { return CityCameraScene{opening, terrain, playback, payphoneTargetLocked}; };
    // processTouchRelease 0x333095 and its action: a double tap on foot is _SetTarget(0, true) (the payphone lock
    // too); a tap with a touch point runs tappedTarget (cityCameraTap).
    const auto release = [&](uint32_t timeMs, bool tapTargets) {
        const bool wasVehicle = world.manager.mode == 2;
        const auto action = cityCameraRelease(world, scene(), timeMs, false, inCinematic, flags240);
        if (action == RetailCameraReleaseAction::doubleTap && !wasVehicle) payphoneTargetLocked = false;
        if (action != RetailCameraReleaseAction::tap || !tapTargets) return;
        const auto tapped = cityCameraTap(world, scene(), flags240, payphoneLock);
        if (tapped.action == CityCameraTapAction::released) payphoneTargetLocked = false;
        if (tapped.action == CityCameraTapAction::locked)
            payphoneTargetLocked = !playback.locoOpponents.count(*tapped.target);
    };
    // OG-148: the right button's drag (or the right stick) is one processTouch per frame with the frame's summed
    // displacement; the first frame without one releases it. Its taps are a still touch and its release at the
    // release time, with no touch point (they feed only the tap and double-tap timing).
    if (input.drag != std::array<float, 2>{} && accepted(input.dragSequence)) {
        cityCameraTouch(world, input.drag, input.nowMs, false, inCinematic);
        finger.dragHeld = true;
    } else if (finger.open && std::exchange(finger.dragHeld, false)) {
        release(input.nowMs, false);
    }
    for (const auto& tap : input.taps) {
        if (!accepted(tap.sequence)) continue;
        cityCameraTouch(world, {}, tap.releaseMs, false, inCinematic);
        release(tap.releaseMs, false);
    }
    // OG-449 / OG-454: the left button is the camera finger. A left touch a frame saw down was passed to processTouch
    // in that frame (its point, +0x9c, and its displacement: the left drag turns the camera, FollowCamera::
    // updateAngles 0x33321c / VehicleCamera::updateAngles 0x3350fc); its end is processTouchRelease in this frame,
    // which decides drag (more than 499 ms, or more than 9 summed per axis), double tap or tap. A touch that began
    // and ended between two frames is one processTouch at its down time with its displacement, then its release.
    for (const auto& touchRelease : input.releases) {
        if (touchRelease.sequence == finger.held) {
            if (!finger.open) continue; // released at the next open frame (below)
            finger.held = 0;
            release(input.nowMs, true);
            continue;
        }
        if (!accepted(touchRelease.sequence)) continue;
        cityCameraTouch(world, {float(touchRelease.net[0]), float(touchRelease.net[1])}, touchRelease.touchMs, false,
                        inCinematic, touchRelease.point);
        release(touchRelease.releaseMs, true);
    }
    if (input.hold && accepted(input.hold->sequence)) {
        if (finger.held && finger.held != input.hold->sequence) release(input.nowMs, true);
        cityCameraTouch(world, {float(input.hold->displacement[0]), float(input.hold->displacement[1])}, input.nowMs,
                        false, inCinematic, input.hold->point);
        finger.held = input.hold->sequence;
    } else if (finger.held && finger.open) {
        // The touch the camera held is gone (released or dropped by a closed frame's clear): CHudManager's first frame
        // with no touch calls processTouchRelease while +0x99 is set.
        finger.held = 0;
        release(input.nowMs, true);
    }
}

std::array<float, 3> cityCameraMoveForward(const CityCameraWorld& world, const CityCameraScene& scene)
{
    CityCameraHost host(const_cast<CityCameraWorld&>(world), scene);
    const auto player = host.position(CityCameraWorld::player);
    const auto target = host.playerTarget(CityCameraWorld::player);
    const auto from = target != retailCameraNull ? player : world.manager.position();
    const auto to = target != retailCameraNull ? host.position(target) : player;
    return {to[0] - from[0], to[1] - from[1], 0};
}

void CityCameraTimeline::advance(CityCameraWorld& world, const CityCameraScene& scene, const void* timeline,
                                 const std::vector<CityCameraMove>& moves, std::optional<uint32_t> followMs,
                                 uint32_t followTransitionMs, double nowMs, const CityCinematicSkips* skips)
{
    if (timeline != source) {
        source = timeline;
        next = 0;
        followed = false;
    }
    for (;;) {
        const bool moveDue = next < moves.size() && moves[next].startMs <= nowMs;
        const bool followDue = followMs && !followed && *followMs <= nowMs;
        if (moveDue && (!followDue || moves[next].startMs <= *followMs)) {
            const auto& move = moves[next++];
            // OG-556: CamSet (12) read while blocking commands are skipped: CameraManager::enterMode(3, 0, 0.0f, 0)
            // (0x33b5e8..0x33b600, literal 0x33b77c) instead of argument2 / 1000.0f.
            const bool skipped = skips && skips->skipped(move.startMs);
            cityCameraSceneShot(world, scene, move.second, static_cast<int32_t>(move.durationMs), skipped);
        } else if (followDue) {
            followed = true;
            cityCameraDefault(world, scene, static_cast<int32_t>(followTransitionMs));
        } else {
            break;
        }
    }
}

void CityCameraTimeline::prime(const void* timeline, const std::vector<CityCameraMove>& moves, double fromMs)
{
    source = timeline;
    followed = false;
    next = 0;
    while (next < moves.size() && moves[next].startMs < fromMs) ++next;
}

CityCameraMatrix cityCameraMatrix(const RetailCameraNode& node, float aspect, CityBounds* spawnQuery)
{
    const auto unit = [](const Vec3& v) {
        const auto length = std::sqrt(dot(v, v));
        if (length <= 0.001f) throw std::runtime_error("Degenerate retail camera orientation.");
        return scale(v, 1 / length);
    };
    const Vec3& eye = node.position;
    const auto forward = unit(add(node.target, scale(eye, -1)));
    // CCameraSceneNode::OnRegisterSceneNode 0x256fbd: up.X += 0.5 when the view is (anti)parallel.
    auto up = node.up;
    const auto upLength = std::sqrt(dot(up, up));
    if (upLength > 0 && std::abs(std::abs(dot(forward, up) / upLength) - 1.f) <= 0.000001f) up[0] += 0.5f;
    const auto right = unit(cross(forward, up));
    const auto down = cross(forward, right);
    // buildProjectionMatrixPerspectiveFov 0x2566a9 (double tan of fov * 0.5) with the node's
    // FOV, near and far (CameraManager 50 degrees, near 50; GS3DStuff::load far 9000).
    const auto focal = static_cast<float>(1.0 / std::tan(double(node.fov) * 0.5));
    const auto nearPlane = node.nearValue;
    const auto farPlane = node.farValue;
    if (spawnQuery) {
        *spawnQuery = {eye, eye};
        // Irrlicht's view-frustum box encloses the eye and the four far-plane corners.
        const auto farCenter = add(eye, scale(forward, farPlane));
        for (float x : {-1.f, 1.f}) {
            for (float y : {-1.f, 1.f}) {
                const auto corner = add(add(farCenter, scale(right, x * farPlane * aspect / focal)),
                                        scale(down, y * farPlane / focal));
                for (size_t axis = 0; axis < corner.size(); ++axis) {
                    spawnQuery->minimum[axis] = std::min(spawnQuery->minimum[axis], corner[axis]);
                    spawnQuery->maximum[axis] = std::max(spawnQuery->maximum[axis], corner[axis]);
                }
            }
        }
    }
    const auto depth = farPlane / (farPlane - nearPlane);
    const auto row = [&](const Vec3& axis, float bias = 0) {
        return std::array<float, 4>{axis[0], axis[1], axis[2], bias - dot(eye, axis)};
    };
    return {row(scale(right, focal / aspect)), row(scale(down, focal)),
            row(scale(forward, depth), -nearPlane * depth), row(forward)};
}
