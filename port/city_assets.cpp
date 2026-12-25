#include "city_assets.h"
#include "asset_reader.h"
#include "bres_reader.h"
#include "filesystem.h"
#include "retail_animation.h"
#include "retail_player.h"
#include "retail_weapon_shop.h"
#include "script_map.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

// OG-420: see city_assets.h. Each leg runs from the current point toward its destination and ends where the XY
// distance left is the radius (a destination already strictly inside it adds no leg). The walk's duration is
// the first whole millisecond past the legs' total length at the clip speed (the arrival test is strict), and
// the last leg is extended to the distance walked by then, so the speed stays the clip's.
void arriveCityCinematicWalk(CityCinematicWalk& travel, bool path)
{
    if (travel.destinations.empty() || !(travel.speedCmPerMs > 0) || (!path && travel.destinations.size() != 1))
        throw std::runtime_error("Invalid retail cinematic walk for " + travel.actor);
    const double radius = cityCinematicArrivalRadius;
    std::array<double, 3> point{travel.from[0], travel.from[1], travel.from[2]};
    std::vector<std::array<double, 3>> ends;
    double length = 0;
    std::optional<size_t> lastLeg;
    std::array<double, 3> lastDirection{};
    for (const auto& destination : travel.destinations) {
        const std::array<double, 3> offset{destination[0] - point[0], destination[1] - point[1], destination[2] - point[2]};
        const double distance = std::hypot(offset[0], offset[1]);
        if (distance >= radius) {
            const double fraction = (distance - radius) / distance;
            for (size_t axis = 0; axis < 3; ++axis) {
                point[axis] += offset[axis] * fraction;
                lastDirection[axis] = offset[axis] / distance; // per XY centimetre
            }
            length += distance - radius;
            lastLeg = ends.size();
        }
        ends.push_back(point);
    }
    const auto speed = static_cast<double>(travel.speedCmPerMs);
    const double durationMs = lastLeg ? std::floor(length / speed) + 1 : 0;
    if (durationMs > UINT32_MAX) throw std::runtime_error("Retail cinematic walk overflow for " + travel.actor);
    travel.durationMs = static_cast<uint32_t>(durationMs);
    if (lastLeg) {
        // The last leg's end, and every point after it (destinations reached without moving), move with it.
        const double extra = durationMs * speed - length;
        for (size_t i = *lastLeg; i < ends.size(); ++i)
            for (size_t axis = 0; axis < 3; ++axis) ends[i][axis] = point[axis] + lastDirection[axis] * extra;
    }
    const auto toFloat = [](const std::array<double, 3>& p) {
        return std::array<float, 3>{static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2])};
    };
    travel.to = toFloat(ends.back());
    travel.waypoints.clear();
    if (path)
        for (const auto& end : ends) travel.waypoints.push_back(toFloat(end));
}

namespace {
// OG-409: a timeline scene's WaitPathEnded (49, Script::executeCommand 0x33ab38) holds the script until the
// actor's path ends (npcWaypoint >= pathSize). The path is the actor's last walk/run-path motion read before
// the wait (ActorWalkPath / ActorRunPath, 34 / 35); when it ends after the wait's time, every motion, fade,
// audio cue and blocking tutorial read after the wait, and the scene's end, start that much later. Runs after
// the scene's motions are bound (their durations come from the locomotion clips).
static void bindCityPathWaits(CityMissionCinematic& scene)
{
    uint32_t delay = 0;
    for (const auto& wait : scene.pathWaits) {
        if (wait.motions > scene.motions.size() || wait.fades > scene.fades.size() ||
            wait.audio > scene.audio.size() || wait.tutorials > scene.blockingTutorials.size())
            throw std::runtime_error("Invalid retail WaitPathEnded position for " + wait.actor);
        // OG-409 review: only the motions, fades, audio cues and blocking tutorials (and the scene's end) are
        // delayed; any other timed entry at or after the wait would keep its pre-wait time.
        const auto after = [&](uint32_t ms) { return ms >= wait.timeMs; };
        bool undelayed = std::any_of(scene.cameras.begin(), scene.cameras.end(), [&](const auto& c) { return after(c.startMs); }) ||
            std::any_of(scene.dialogue.begin(), scene.dialogue.end(), [&](const auto& d) { return after(d.startMs); }) ||
            std::any_of(scene.placements.begin(), scene.placements.end(), [&](const auto& p) { return after(p.timeMs); }) ||
            std::any_of(scene.vehicleDrives.begin(), scene.vehicleDrives.end(), [&](const auto& v) { return after(v.startMs); }) ||
            std::any_of(scene.deferredDisables.begin(), scene.deferredDisables.end(), [&](const auto& d) { return after(d.first); }) ||
            (scene.followCameraMs && after(*scene.followCameraMs)) || (scene.missionOverMs && after(*scene.missionOverMs)) ||
            !scene.killTags.empty() || !scene.npcWeapons.empty();
        for (const auto& [actor, animations] : scene.actorAnimations)
            undelayed |= std::any_of(animations.begin(), animations.end(), [&](const auto& a) { return after(a.startMs); });
        if (undelayed)
            throw std::runtime_error("unported: WaitPathEnded 0x0033ab38 for " + wait.actor +
                                     " before a cinematic entry bindCityPathWaits does not delay.");
        const auto path = std::find_if(scene.motions.rbegin() + static_cast<std::ptrdiff_t>(scene.motions.size() - wait.motions),
            scene.motions.rend(), [&](const auto& motion) {
                return motion.travel.actor == wait.actor && !motion.travel.waypoints.empty();
            });
        if (path == scene.motions.rend())
            throw std::runtime_error("unported: WaitPathEnded 0x0033ab38 for " + wait.actor + " without a path motion.");
        const uint32_t at = wait.timeMs + delay;
        const uint32_t end = path->travel.startMs + path->travel.durationMs;
        if (end <= at) continue;
        const uint32_t extra = end - at;
        // OG-496: the weapon limits read after this wait.
        const auto waitIndex = static_cast<size_t>(&wait - scene.pathWaits.data());
        for (auto& limit : scene.weaponLimits)
            if (limit.pathWaits > waitIndex) limit.timeMs += extra;
        // OG-505: the CinematicStart / CinematicEnd read after this wait.
        for (auto* marker : {&scene.cinematicStart, &scene.cinematicEnd})
            if (*marker && (*marker)->pathWaits > waitIndex) (*marker)->timeMs += extra;
        for (size_t i = wait.motions; i < scene.motions.size(); ++i) scene.motions[i].travel.startMs += extra;
        for (size_t i = wait.fades; i < scene.fades.size(); ++i) scene.fades[i].startMs += extra;
        for (size_t i = wait.audio; i < scene.audio.size(); ++i) scene.audio[i].timeMs += extra;
        for (size_t i = wait.tutorials; i < scene.blockingTutorials.size(); ++i)
            scene.blockingTutorials[i].timeMs += extra;
        scene.durationMs += extra;
        delay += extra;
    }
}

// OG-413: a timeline scene's WaitForStop (5, Script::executeCommand 0x33b6be) holds the script until the named
// object stops. For an NPC the test is +0x164 & 0x4000 (0x33bbce..0x33bbd6): NPC::walkToLocation 0x2fd7c5 clears
// it (+0x164 &= 0xffffbfe1, |= 1) and NPC::Update sets it (0x300848..0x30084e, with an EventManager event and
// Character::startTurn) when the walk ends; for the player and a Character it is the movement flags' 0xfe bits.
// The walk is the actor's last walk/run motion read before the wait (ActorWalkTo / ActorRunTo / paths, 25 / 26 /
// 34 / 35); when it ends after the wait's time, every timed entry after the wait, and the scene's end, starts that
// much later. Runs after the scene's motions, animations, placements, dialogue and cameras are bound. An actor
// with no walk before the wait, or a wait in a scene with path waits, stops strictly (the stopped state of an
// actor never told to walk is not established here).
// OG-416: the player's case. PlayerTest::walkToLocation 0x301535 sets +0xf0 |= 0x8000 and calls
// Character::walkToLocation 0x2f400d, which stores the walking state 2 in the low byte of Character +0xec
// (PlayerTest +0xf0, the word case 5 tests & 0xfe at 0x33bf78..0x33bf7e); PlayerTest::Update 0x304ec9 tests
// 0x8000 (0x305112), and once the squared distance to the destination is below +0x7c (0x305192) clears it
// (0x30565e, mask 0xffff7fff) and calls vt+0xc, PlayerTest::Stop 0x301a3d (vtable 0x4aaf30 + 8 + 0xc), whose
// Character::Stop 0x2f1d3d stores the idle state 1. So WaitForStop(Player) also passes when the player's walk
// ends. Entries read after the wait at the wait's own time (StopWait::after) start at the walk's end too; the
// entries of such a kind at that time must all be ones read after the wait (otherwise the order is not kept
// and the bind stops strictly). Motions read after the wait always move. `extras` are route times read from
// the scene's own commands (script 31's 38 van entry).
static void bindCityStopWaits(CityMissionCinematic& scene,
                              std::initializer_list<std::optional<uint32_t>*> extras = {})
{
    if (!scene.pathWaits.empty() && !scene.stopWaits.empty())
        throw std::runtime_error("unported: WaitForStop 0x0033b6be in a scene with WaitPathEnded.");
    uint32_t delay = 0;
    for (const auto& wait : scene.stopWaits) {
        const auto where = " (script " + std::to_string(wait.script) + " command " + std::to_string(wait.command) + ")";
        if (wait.motions > scene.motions.size())
            throw std::runtime_error("unported: WaitForStop 0x0033b6be for " + wait.actor +
                                     " in a cinematic without actor motions" + where + ".");
        if (std::any_of(scene.vehicleDrives.begin(), scene.vehicleDrives.end(),
                        [&](const auto& drive) { return drive.actor == wait.actor; }))
            throw std::runtime_error("unported: WaitForStop 0x0033b6be for the driven vehicle " + wait.actor + where + ".");
        const auto walk = std::find_if(scene.motions.rbegin() + static_cast<std::ptrdiff_t>(scene.motions.size() - wait.motions),
            scene.motions.rend(), [&](const auto& motion) { return motion.travel.actor == wait.actor; });
        if (walk == scene.motions.rend())
            throw std::runtime_error("unported: WaitForStop 0x0033b6be for " + wait.actor + " without a walk motion" +
                                     where + ".");
        const uint32_t at = wait.timeMs + delay;
        const auto& after = wait.after;
        const auto count = [&](const auto& items, auto time) {
            return static_cast<uint32_t>(std::count_if(items.begin(), items.end(), [&](const auto& item) { return time(item) == at; }));
        };
        const auto require = [&](const char* kind, uint32_t read, uint32_t found) {
            if (read && read != found)
                throw std::runtime_error("unported: WaitForStop 0x0033b6be for " + wait.actor + where + ": " +
                                         std::to_string(found) + " " + kind + " at its own time, " + std::to_string(read) +
                                         " read after it.");
        };
        require("cameras", after.cameras, count(scene.cameras, [](const auto& c) { return c.startMs; }));
        require("fades", after.fades, count(scene.fades, [](const auto& f) { return f.startMs; }));
        require("dialogue lines", after.dialogue, count(scene.dialogue, [](const auto& d) { return d.startMs; }));
        require("audio cues", after.audio, count(scene.audio, [](const auto& a) { return a.timeMs; }));
        require("placements", after.placements, count(scene.placements, [](const auto& p) { return p.timeMs; }));
        require("vehicle drives", after.drives, count(scene.vehicleDrives, [](const auto& v) { return v.startMs; }));
        require("deferred disables", after.disables, count(scene.deferredDisables, [](const auto& d) { return d.first; }));
        require("blocking tutorials", after.tutorials, count(scene.blockingTutorials, [](const auto& t) { return t.timeMs; }));
        for (const auto& [actor, read] : after.animations) {
            const auto track = scene.actorAnimations.find(actor);
            require("animations", read, track == scene.actorAnimations.end() ? 0 :
                    count(track->second, [](const auto& a) { return a.startMs; }));
        }
        if (after.followCamera && scene.followCameraMs != at)
            require("follow cameras", after.followCamera, 0);
        if (after.missionOver && scene.missionOverMs != at)
            require("MissionOver", after.missionOver, 0);
        const uint32_t end = walk->travel.startMs + walk->travel.durationMs;
        if (end <= at) continue;
        const uint32_t extra = end - at;
        const auto shift = [&](uint32_t& ms, bool readAfter) {
            if (ms > at || (readAfter && ms == at)) ms += extra;
        };
        // OG-496: the weapon limits read after this wait.
        const auto waitIndex = static_cast<size_t>(&wait - scene.stopWaits.data());
        for (auto& limit : scene.weaponLimits)
            if (limit.stopWaits > waitIndex) limit.timeMs += extra;
        // OG-505: the CinematicStart / CinematicEnd read after this wait.
        for (auto* marker : {&scene.cinematicStart, &scene.cinematicEnd})
            if (*marker && (*marker)->stopWaits > waitIndex) (*marker)->timeMs += extra;
        for (auto& camera : scene.cameras) shift(camera.startMs, after.cameras);
        for (auto& fade : scene.fades) shift(fade.startMs, after.fades);
        for (auto& line : scene.dialogue) shift(line.startMs, after.dialogue);
        for (auto& cue : scene.audio) shift(cue.timeMs, after.audio);
        for (auto& cue : scene.placements) shift(cue.timeMs, after.placements);
        for (auto& [actor, animations] : scene.actorAnimations) {
            const bool readAfter = after.animations.count(actor) != 0;
            for (auto& animation : animations) shift(animation.startMs, readAfter);
        }
        for (size_t i = wait.motions; i < scene.motions.size(); ++i) scene.motions[i].travel.startMs += extra;
        for (auto& drive : scene.vehicleDrives) shift(drive.startMs, after.drives);
        for (auto& disable : scene.deferredDisables) shift(disable.first, after.disables);
        for (auto& tutorial : scene.blockingTutorials) shift(tutorial.timeMs, after.tutorials);
        if (scene.followCameraMs) shift(*scene.followCameraMs, after.followCamera);
        if (scene.missionOverMs) shift(*scene.missionOverMs, after.missionOver);
        for (auto* time : extras) {
            if (!*time) continue;
            if (**time == at)
                throw std::runtime_error("unported: WaitForStop 0x0033b6be for " + wait.actor + where +
                                         ": a route time at its own time.");
            shift(**time, false);
        }
        scene.durationMs += extra;
        delay += extra;
    }
}

struct CityHighlightEntry {
    std::string model;
    int32_t icon = -1;
};

std::vector<CityHighlightEntry> readHighlights(FileSystemBase& assets)
{
    const std::string path = "Highlights.array";
    const auto bytes = readAsset(assets, path, 64 * 1024);
    CityDataReader stream(path, bytes);
    const auto count = stream.integer();
    constexpr size_t minimumBytesPerEntry = 8;
    if (bytes.size() < 8 || count > (bytes.size() - 8) / minimumBytesPerEntry)
        throw std::runtime_error("Invalid retail highlight model count.");
    std::vector<CityHighlightEntry> entries(count);
    for (auto& entry : entries) {
        entry.model = stream.string();
        if (entry.model.empty()) throw std::runtime_error("Empty retail highlight model path.");
    }
    if (stream.integer() != count) throw std::runtime_error("Invalid retail highlight icon count.");
    for (auto& entry : entries) entry.icon = stream.signedInteger();
    stream.finish();
    return entries;
}

// OG-415: the melee AI's clips (cityMeleeClipNames) bound to one actor's model, keyed by Character animation id.
std::map<int32_t, CityAnimationClip> cityMeleeClips(const CityAnimationLibrary& library, const CityScene& model)
{
    std::map<int32_t, CityAnimationClip> clips;
    for (const auto& [id, name] : cityMeleeClipNames) clips.emplace(id, readClip(library, &model, name));
    return clips;
}
}

std::map<uint8_t, CityActor> loadCitySpawnActors(FileSystemBase& assets, const CityAssets& city,
                                                 CityAnimationLibraries& libraries)
{
    // OG-389: the load's one decoded anim_ingame.bdae (CityAnimationLibraries), shared with the opening,
    // the spawn cars and the Character globals.
    const auto& animations = *libraries.require(retailActorAnimationResource);
    std::map<uint8_t, CityActor> actors;
    for (const auto& [id, definition] : city.spawnMetatypes) {
        auto& actor = actors[id];
        actor.name = definition.name;
        actor.model = loadCityScene(assets, definition.model);
        actor.scale = definition.scale;
        if (definition.objectType != 5) continue;
        actor.skins = readActorSkins(actor.model);
        if (actor.skins.empty()) throw std::runtime_error("Missing ambient pedestrian skin for " + definition.model);
        actor.fightIdle = readClip(animations, &actor.model, "move_idle");
        actor.pursuitWalk = readClip(animations, &actor.model, "move_walk");
        // OG-442: the metatype's Structs::NPC record (CreateGameObjectFromMetatype's NPC::Load 0x2fdcfd: LevelObject::Load's
        // +4 from objectFields[0], then the eleven words: +428 (record +0x48), +0xd8 maximum and +0xdc current health
        // (record +0x60, 0x2fdd20..0x2fdd2a), the cash drop, the weapon type), as an opening placement's NPC record.
        if (id >= city.metatypes.records.size())
            throw std::runtime_error("Missing retail spawn metatype record " + std::to_string(id));
        CityDataReader record("metatypes.gmap", city.metatypes.records[id].encoded);
        if (record.signedInteger() != 5) throw std::runtime_error("Retail spawn metatype " + definition.name + " is no NPC.");
        CitySpawnMetatype basic{};
        readBasicObject(record, basic);
        CityNpcRecord npc{static_cast<uint32_t>(basic.objectFields[0])};
        for (auto& field : npc.fields) field = record.signedInteger();
        record.finish();
        actor.npcRecord = npc;
        actor.npcHealth = npc.fields[6];
        actor.npcFaction = npc.fields[4];
        // OG-489: the clips its NPC code selects (the car hit, the shot, the death and the get-up), bound to its model.
        for (const auto& [clipId, clipName] : cityPedestrianClipNames)
            actor.combatClips.emplace(clipId, readClip(animations, &actor.model, clipName));
        // OG-524: a pedestrian whose AIManager::addAI 0x340455 controller attacks (+428 1 / 2 CivAgressiveController,
        // 3 CopController) runs NPC::attackTarget() 0x2ff5d1's fists and gun clips, as a fight NPC (cityMeleeClipNames),
        // and a cop's Beretta its own (cityCopClipNames: Character::goToCombatIdle 0x2f2581 / ready 0x2f26ad for +428 3).
        if (npc.fields[0] == 1 || npc.fields[0] == 2 || npc.fields[0] == 3) {
            for (const auto& [clipId, clipName] : cityMeleeClipNames)
                actor.combatClips.emplace(clipId, readClip(animations, &actor.model, clipName));
            for (const auto& [clipId, clipName] : cityCopClipNames)
                actor.combatClips.emplace(clipId, readClip(animations, &actor.model, clipName));
        }
        // OG-537: a cop's car clips (cityCrewClipNames: the crew of a police car's EvNPCVehicle 23 case), by their
        // anim_ingame index (Character::setAnimation's id), whose name the load checks.
        if (npc.fields[0] == 3)
            for (const auto& [clipId, clipName] : cityCrewClipNames) {
                if (static_cast<size_t>(clipId) >= animations.clips.size() ||
                    _stricmp(animations.clips[static_cast<size_t>(clipId)].name.c_str(), clipName) != 0)
                    throw std::runtime_error("Retail anim_ingame clip " + std::to_string(clipId) + " is not " + clipName);
                actor.combatClips.emplace(clipId, readClipIndexed(animations, &actor.model, static_cast<uint32_t>(clipId),
                                                                  clipName, false));
            }
    }
    return actors;
}

std::vector<CityHighlight> loadCityHighlights(FileSystemBase& assets, CityAnimationLibraries& libraries)
{
    const auto entries = readHighlights(assets);
    std::vector<CityHighlight> highlights;
    highlights.reserve(entries.size());
    for (const auto& entry : entries) {
        auto model = loadCityScene(assets, entry.model);
        // OG-389: the scene's library from the load's one owner (the same name the highlight pools'
        // constructScene / constructAnimator reach), not a decode of this CityScene copy.
        auto animation = readClip(*libraries.require(entry.model), &model, "AUTO_SceneAnims_Range");
        highlights.push_back({std::move(model), std::move(animation), entry.icon});
    }
    return highlights;
}

std::optional<size_t> CityLodGroup::select(float distanceSquared) const
{
    if (levels.empty() || (maximumSquared && distanceSquared > *maximumSquared)) return std::nullopt;
    const auto next = std::lower_bound(levels.begin(), levels.end(), distanceSquared,
        [](const Level& level, float distance) { return level.distanceSquared < distance; });
    return (next == levels.begin() ? next : std::prev(next))->node;
}

std::optional<float> cityTriangleHeight(const std::array<float, 3>& a, const std::array<float, 3>& b,
                                        const std::array<float, 3>& c, const std::array<float, 3>& position)
{
    if (position[0] < std::min({a[0], b[0], c[0]}) || position[0] > std::max({a[0], b[0], c[0]}) ||
        position[1] < std::min({a[1], b[1], c[1]}) || position[1] > std::max({a[1], b[1], c[1]}))
        return std::nullopt;
    const float ux = b[0] - a[0], uy = b[1] - a[1];
    const float vx = c[0] - a[0], vy = c[1] - a[1];
    const float determinant = ux * vy - uy * vx;
    if (std::abs(determinant) <= 0.001f) return std::nullopt;
    const float x = position[0] - a[0], y = position[1] - a[1];
    const float s = (x * vy - y * vx) / determinant, t = (ux * y - uy * x) / determinant;
    if (s < 0 || t < 0 || s + t > 1) return std::nullopt;
    return a[2] + (b[2] - a[2]) * s + (c[2] - a[2]) * t;
}

std::optional<CityNavigation::GroundHit> CityNavigation::sampleGround(
    const CityMesh& mesh, TriangleRef seed, const std::array<float, 3>& localPosition, float rise, float drop) const
{
    if (seed.buffer >= buffers.size() || seed.indexOffset % 3) return std::nullopt;
    const auto& overlaps = buffers[seed.buffer].overlaps;
    const size_t triangle = seed.indexOffset / 3;
    if (triangle >= overlaps.size()) return std::nullopt;
    std::optional<GroundHit> result;
    const auto sample = [&](TriangleRef reference) {
        const auto vertices = reference.vertices(mesh);
        if (!vertices) return;
        const auto height = cityTriangleHeight(mesh.positions.at((*vertices)[0]), mesh.positions.at((*vertices)[1]),
                                               mesh.positions.at((*vertices)[2]), localPosition);
        if (!height) return;
        const float difference = *height - localPosition[2];
        if (difference < -drop || difference > rise) return;
        if (!result || std::abs(difference) < std::abs(result->height - localPosition[2]))
            result = GroundHit{reference, *height};
    };
    sample(seed);
    for (const auto& candidate : overlaps[triangle]) sample(candidate);
    return result;
}

std::vector<CityNavigation::TriangleRef> CityNavigation::cliffFaces(uint16_t vertex) const
{
    const size_t key = size_t(vertex) * 2;
    if (key + 1 >= cliffVertexKeys.size()) return {};
    const size_t start = cliffVertexKeys[key], count = cliffVertexKeys[key + 1];
    const auto buffer = static_cast<uint16_t>(materialBuffers[static_cast<size_t>(Material::cliff)]);
    std::vector<TriangleRef> faces;
    faces.reserve(count);
    for (size_t i = start; i < start + count; ++i) {
        const auto offset = cliffTriangles.at(i);
        if (offset != UINT16_MAX) faces.push_back({buffer, offset});
    }
    return faces;
}

std::vector<CityNavigation::TriangleRef> CityNavigation::findRoute(
    const CityMesh& mesh, TriangleRef start, TriangleRef goal, RouteMode mode,
    std::optional<std::array<float, 3>> localTarget) const
{
    const auto center = [&](TriangleRef triangle) -> std::optional<std::array<float, 3>> {
        if (triangle.buffer >= buffers.size() ||
            triangle.indexOffset / 3 >= buffers[triangle.buffer].roadFlags.size())
            return std::nullopt;
        const auto vertices = triangle.vertices(mesh);
        if (!vertices) return std::nullopt;
        const auto& a = mesh.positions.at((*vertices)[0]);
        const auto& b = mesh.positions.at((*vertices)[1]);
        const auto& c = mesh.positions.at((*vertices)[2]);
        return std::array{(a[0] + b[0] + c[0]) / 3, (a[1] + b[1] + c[1]) / 3,
                          (a[2] + b[2] + c[2]) / 3};
    };
    const auto passable = [&](uint16_t buffer) {
        const auto matches = [&](Material material) {
            return materialBuffers[static_cast<size_t>(material)] == buffer;
        };
        if (mode == RouteMode::vehicle) return matches(Material::road) || matches(Material::intersection);
        if (mode == RouteMode::pedestrian) return matches(Material::sidewalk);
        return true;
    };
    const auto startCenter = center(start), goalCenter = center(goal);
    if (!startCenter || !goalCenter) return {};
    const auto distanceScore = [&](const auto& a, const auto& b) {
        if (mode == RouteMode::unrestricted)
            return std::hypot(double(a[0]) - b[0], double(a[1]) - b[1], double(a[2]) - b[2]);
        // ComputeShortestPath accumulates squared center distances with material cost 1.
        const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
        return static_cast<double>(x * x + y * y + z * z);
    };
    const auto target = localTarget.value_or(*goalCenter);
    const auto key = [](TriangleRef triangle) {
        return std::pair{triangle.buffer, triangle.indexOffset};
    };
    struct Visit { double cost; TriangleRef previous; };
    struct Candidate {
        double estimate, cost;
        TriangleRef triangle;
    };
    const auto later = [&](const Candidate& a, const Candidate& b) {
        if (a.estimate != b.estimate) return a.estimate > b.estimate;
        return key(a.triangle) > key(b.triangle);
    };
    std::priority_queue<Candidate, std::vector<Candidate>, decltype(later)> queue(later);
    std::vector<Candidate> retailFrontier;
    const bool retail = mode != RouteMode::unrestricted;
    const auto enqueue = [&](const Candidate& candidate) {
        if (!retail) {
            queue.push(candidate);
            return;
        }
        const auto existing = std::find_if(retailFrontier.begin(), retailFrontier.end(),
            [&](const Candidate& entry) { return key(entry.triangle) == key(candidate.triangle); });
        if (existing != retailFrontier.end()) *existing = candidate;
        else retailFrontier.push_back(candidate);
    };
    const auto take = [&]() -> std::optional<Candidate> {
        if (!retail) {
            if (queue.empty()) return std::nullopt;
            const auto candidate = queue.top();
            queue.pop();
            return candidate;
        }
        auto selected = retailFrontier.end();
        float cutoff = static_cast<float>(999999999);
        // FindLowerCostNode scans in insertion order and truncates each new best to an integer.
        for (auto it = retailFrontier.begin(); it != retailFrontier.end(); ++it) {
            if (it->estimate >= cutoff) continue;
            selected = it;
            cutoff = static_cast<float>(std::trunc(it->estimate));
        }
        if (selected == retailFrontier.end()) return std::nullopt;
        const auto candidate = *selected;
        retailFrontier.erase(selected);
        return candidate;
    };
    std::map<std::pair<uint16_t, uint16_t>, Visit> visits;
    visits.emplace(key(start), Visit{0, start});
    enqueue({retail ? 0 : distanceScore(*startCenter, target), 0, start});
    while (const auto candidate = take()) {
        const auto& current = *candidate;
        if (current.cost != visits.at(key(current.triangle)).cost) continue;
        if (key(current.triangle) == key(goal)) {
            std::vector<TriangleRef> route{goal};
            while (key(route.back()) != key(start))
                route.push_back(visits.at(key(route.back())).previous);
            std::reverse(route.begin(), route.end());
            return route;
        }
        const auto currentCenter = center(current.triangle);
        for (size_t edge = 0; edge < 3; ++edge) {
            const auto next = neighbor(current.triangle, edge);
            if (!next || !passable(next->buffer)) continue;
            if (mode == RouteMode::vehicle) {
                const auto flags = buffers[current.triangle.buffer].roadFlags[current.triangle.indexOffset / 3];
                if (!cityRoadAllowsExit(flags, edge)) continue;
            }
            const auto nextCenter = center(*next);
            if (!nextCenter) continue;
            auto cost = current.cost + distanceScore(*currentCenter, *nextCenter);
            if (mode != RouteMode::unrestricted) cost = static_cast<float>(cost);
            const auto previous = visits.find(key(*next));
            if (previous != visits.end() && previous->second.cost <= cost) continue;
            visits.insert_or_assign(key(*next), Visit{cost, current.triangle});
            auto estimate = cost + distanceScore(*nextCenter, target);
            if (mode != RouteMode::unrestricted) estimate = static_cast<float>(estimate);
            enqueue({estimate, cost, *next});
        }
    }
    return {};
}

std::optional<uint8_t> CityNavigation::roadFlags(const CitySpawnPoint& point) const
{
    if (point.terrainBuffer >= buffers.size() || point.terrainIndexOffset % 3 != 0) return std::nullopt;
    const auto& flags = buffers[point.terrainBuffer].roadFlags;
    const size_t triangle = point.terrainIndexOffset / 3;
    return triangle < flags.size() ? std::optional<uint8_t>{flags[triangle]} : std::nullopt;
}

std::optional<std::array<uint16_t, 3>> CityNavigation::TriangleRef::vertices(const CityMesh& mesh) const
{
    if (buffer >= mesh.buffers.size() || indexOffset % 3 != 0) return std::nullopt;
    const auto& indices = mesh.buffers[buffer].indices;
    const size_t offset = indexOffset;
    if (offset + 3 > indices.size()) return std::nullopt;
    return std::array{indices[offset], indices[offset + 1], indices[offset + 2]};
}

std::optional<std::array<float, 3>> CityNavigation::edgeWaypoint(
    const CityMesh& mesh, TriangleRef source, TriangleRef target, const std::array<float, 3>& origin)
{
    const auto first = source.vertices(mesh), second = target.vertices(mesh);
    if (!first || !second) return std::nullopt;
    std::optional<uint16_t> shared;
    for (const auto index : *first) {
        if (std::find(second->begin(), second->end(), index) == second->end()) continue;
        if (!shared) {
            shared = index;
            continue;
        }
        const auto& a = mesh.positions.at(*shared);
        const auto& b = mesh.positions.at(index);
        return std::array{(a[0] + b[0]) * 0.5f + origin[0],
                          (a[1] + b[1]) * 0.5f + origin[1],
                          (a[2] + b[2]) * 0.5f + origin[2] + 3.f};
    }
    return std::nullopt;
}

std::optional<std::array<uint16_t, 3>> CitySpawnPoint::terrainTriangle(const CityMesh& heightMesh) const
{
    return CityNavigation::TriangleRef{terrainBuffer, terrainIndexOffset}.vertices(heightMesh);
}

uint8_t CitySpawnGroup::choose(uint32_t random) const
{
    if (metatypes.empty()) throw std::runtime_error("Cannot choose from an empty retail spawn group.");
    return metatypes[random % metatypes.size()];
}

std::optional<uint8_t> CitySpawnGroup::chooseForSpawn(uint32_t random, int spawnedCops, int copLimit,
                                                      bool alternateCopContext) const
{
    constexpr uint8_t policeCar = 38, policeOfficer = 48, alternateOfficer = 161;
    const auto metatype = choose(random);
    if (spawnedCops < copLimit) {
        if (random & 1) {
            if (objectType == 3) return policeCar;
            if (objectType == 5) return alternateCopContext ? alternateOfficer : policeOfficer;
        }
    } else if (isCityPoliceMetatype(metatype)) {
        return std::nullopt;
    }
    return metatype;
}

uint32_t CitySpawnGroup::spawnDelayMs(bool eligible, uint32_t random) const
{
    // SpawnPoint uses the car timings for moving and parked vehicles.
    const bool vehicle = objectType == 3 || objectType == 11;
    if (eligible) return vehicle ? 2000 + random % 2000 : 5000 + random % 3000;
    return vehicle ? 500 + random % 500 : 1000 + random % 1000;
}

std::array<std::array<float, 3>, 2> CitySpawnGroup::spawnCenters(
    const std::array<float, 3>& eye, const std::array<float, 3>& target, float actorHeight,
    std::optional<float> vehicleSpeed) const
{
    const float x = target[0] - eye[0], y = target[1] - eye[1], z = target[2] - eye[2];
    const float length = std::sqrt(x * x + y * y + z * z);
    const float inverse = length > 0 ? 1.f / length : 0.f;
    const bool isVehicle = objectType == 3 || objectType == 11;
    const float lead = isVehicle && vehicleSpeed && *vehicleSpeed >= 100 ? 1000.f : 0.f;
    const float inner = objectType == 3 ? 3039.f : objectType == 11 ? 1500.f : 1000.f;
    const float outer = objectType == 3 ? 3900.f : objectType == 11 ? 3000.f : 1700.f;
    const auto center = [&](float distance) -> std::array<float, 3> {
        return {eye[0] + x * inverse * distance, eye[1] + y * inverse * distance, actorHeight};
    };
    return {center(inner + lead), center(outer + lead)};
}

size_t CitySpawnGroup::populationIndex() const
{
    switch (objectType) {
    case 3: return 0;
    case 11: return 2;
    case 16: return 3;
    default: return 1;
    }
}

bool citySpawnPointHasCloseNeighbors(const std::array<float, 3>& position, const std::vector<CitySpawnNeighbor>& objects)
{
    for (const auto& neighbor : objects) {
        if (neighbor.objectType == 6 || !(neighbor.flags & 1)) continue; // s_type 6 (a checkpoint), +4 bit 0
        const auto x = neighbor.position[0] - position[0];
        const auto y = neighbor.position[1] - position[1];
        if (x * x + y * y < 1000000.f) return true;
    }
    return false;
}

// OG-659 review diagnostic only: OPENGANGSTAR_OG659_LEGACY_MIRRORED_YAW=1 keeps authored angles as pose angles (every yaw
// that is not a multiple of 180 degrees mirrored), so moved outputs can be compared with the earlier baseline.
bool cityOg659LegacyMirroredYaw()
{
    static const bool legacy = [] {
        const char* value = std::getenv("OPENGANGSTAR_OG659_LEGACY_MIRRORED_YAW");
        return value && std::string_view(value) == "1";
    }();
    return legacy;
}

float authoredPoseYaw(float authoredDegrees)
{
    return cityOg659LegacyMirroredYaw() ? authoredDegrees : 0.f - authoredDegrees;
}

float poseAuthoredYaw(float poseDegrees) { return authoredPoseYaw(poseDegrees); } // the conversion is its own inverse

std::array<float, 3> authoredPoseRotation(const std::array<float, 3>& authoredDegrees)
{
    if ((authoredDegrees[0] == 0 && authoredDegrees[1] == 0) || cityOg659LegacyMirroredYaw())
        return {authoredDegrees[0], authoredDegrees[1], authoredPoseYaw(authoredDegrees[2])};
    // The scene matrix is the transpose of Rz(Z) Ry(Y) Rx(X); placementTransform's is Rz(yaw) Ry(b) Rx(a). The angles
    // a, b and yaw are read from the transposed product's elements.
    constexpr double radians = 0.017453292519943295;
    const double sx = std::sin(authoredDegrees[0] * radians), cx = std::cos(authoredDegrees[0] * radians);
    const double sy = std::sin(authoredDegrees[1] * radians), cy = std::cos(authoredDegrees[1] * radians);
    const double sz = std::sin(authoredDegrees[2] * radians), cz = std::cos(authoredDegrees[2] * radians);
    return {float(std::atan2(cx * sy * sz - sx * cz, cx * cy) / radians),
            float(-std::asin(std::clamp(cx * sy * cz + sx * sz, -1., 1.)) / radians),
            float(std::atan2(sx * sy * cz - cx * sz, cy * cz) / radians)};
}

float authoredPoseHeading(const std::array<float, 3>& authoredDegrees)
{
    if ((authoredDegrees[0] == 0 && authoredDegrees[1] == 0) || cityOg659LegacyMirroredYaw())
        return authoredPoseYaw(authoredDegrees[2]);
    constexpr double radians = 0.017453292519943295;
    const auto pose = authoredPoseRotation(authoredDegrees);
    const double sx = std::sin(pose[0] * radians), cx = std::cos(pose[0] * radians), sy = std::sin(pose[1] * radians);
    const double sz = std::sin(pose[2] * radians), cz = std::cos(pose[2] * radians);
    // placementTransform's second column negated, (x, y); atan2(x, -y).
    return float(std::atan2(cx * sz - sx * sy * cz, cx * cz + sx * sy * sz) / radians);
}

bool CitySpawnGroup::canSpawn(const CitySpawnPoint& point, const CitySpawnContext& context) const
{
    struct SpawnLimits { unsigned cap; float innerSquared, outerSquared; };
    constexpr std::array<SpawnLimits, 4> limitsByClass{{
        {3, 6250000, 32397042}, {3, 4000000, 9000000},
        {2, 6250000, 10240000}, {5, 4000000, 9000000}
    }};
    const auto index = populationIndex();
    const auto& limits = limitsByClass[index];
    const auto& counts = context.activeCounts;
    if (counts[index] >= limits.cap || counts[0] + counts[1] + counts[2] + counts[3] > 5)
        return false;

    const auto distanceSquared = [&](const std::array<float, 3>& center) {
        const auto x = center[0] - point.position[0], y = center[1] - point.position[1];
        const auto z = center[2] - point.position[2];
        return x * x + y * y + z * z;
    };
    if (std::abs(context.innerCenter[2] - point.position[2]) >= 300 ||
        distanceSquared(context.innerCenter) < limits.innerSquared ||
        distanceSquared(context.outerCenter) > limits.outerSquared)
        return false;

    if ((objectType == 3 || objectType == 11) && citySpawnPointHasCloseNeighbors(point.position, context.nearbyObjects))
        return false;
    if (objectType != 3) return true;
    if (!context.traffic) return false;
    const auto& traffic = *context.traffic;
    const auto roadSpeed = cityRoadSpeedPerFrame(traffic.roadFlags);
    constexpr float radiansPerDegree = 0.0174532925f;
    const auto rotation = authoredPoseRotation(point.rotation); // OG-659
    const float x = rotation[0] * radiansPerDegree;
    const float y = rotation[1] * radiansPerDegree;
    const float z = rotation[2] * radiansPerDegree;
    const float sx = std::sin(x), cx = std::cos(x);
    const float sy = std::sin(y), sz = std::sin(z), cz = std::cos(z);
    // The spawn rotation applied to the retail forward vector (0, -1, 0): placementTransform's second column negated.
    const std::array<float, 3> forward{cx * sz - sx * sy * cz,
                                      -cx * cz - sx * sy * sz,
                                      -sx * std::cos(y)};
    float closing = 0;
    for (size_t i = 0; i < forward.size(); ++i) {
        const float relativeVelocity = roadSpeed * forward[i] - traffic.actorSpeed * traffic.actorForward[i];
        closing += (point.position[i] - traffic.actorPosition[i]) * relativeVelocity;
    }
    return closing <= 0;
}

CityScriptCheckpoint decodeCityScriptCheckpoint(const CityScriptCommand& command)
{
    if (command.opcode != 64 && command.opcode != 105)
        throw std::runtime_error("Expected a retail checkpoint opcode.");
    const std::string path = scriptMapPath;
    CityDataReader reader(path, command.payload);
    return readCheckpointCommand(reader, command.opcode);
}

CityWaitEscape decodeCityWaitEscape(const CityScriptCommand& command)
{
    if (command.opcode != 101) throw std::runtime_error("Expected retail WaitEscape opcode.");
    const std::string path = scriptMapPath;
    CityDataReader reader(path, command.payload);
    return readWaitEscape(reader);
}

std::string decodeCityWaitStolen(const CityScriptCommand& command)
{
    if (command.opcode != 89) throw std::runtime_error("Expected retail WaitStolen opcode.");
    const std::string path = scriptMapPath;
    CityDataReader reader(path, command.payload);
    return readScriptObject(reader);
}

std::string decodeCityWaitForStop(const CityScriptCommand& command)
{
    // Structs::WaitForStop (opcode 5, 0x33b6be): blocks until the named object stopped.
    if (command.opcode != 5) throw std::runtime_error("Expected the retail WaitForStop opcode.");
    const std::string path = "retail WaitForStop";
    CityDataReader reader(path, command.payload);
    return readScriptObject(reader);
}

std::string decodeCityStopObject(const CityScriptCommand& command)
{
    // Structs::StopObject (opcode 99, 0x33a280): findObject, then LevelObject::Stop (vtable +0x70).
    // It is not a vehicle exit; ActorGetOut is opcode 39 (0x33af0c).
    if (command.opcode != 99) throw std::runtime_error("Expected the retail StopObject opcode.");
    const std::string path = "retail StopObject";
    CityDataReader reader(path, command.payload);
    return readScriptObject(reader);
}

std::string decodeCityFightSideActor(const CityScriptCommand& command)
{
    if (command.opcode != 44 && command.opcode != 45)
        throw std::runtime_error("Expected a retail fight side command.");
    const std::string path = scriptMapPath;
    CityDataReader reader(path, command.payload);
    return readScriptObject(reader);
}

std::string decodeCityKillTarget(const CityScriptCommand& command)
{
    if (command.opcode != 85) throw std::runtime_error("Expected the retail kill target opcode.");
    const std::string path = "retail kill target";
    CityDataReader reader(path, command.payload);
    return readScriptObject(reader);
}

std::string decodeCityWaitKilled(const CityScriptCommand& command)
{
    if (command.opcode != 87) throw std::runtime_error("Expected the retail WaitKilled opcode.");
    const std::string path = "retail WaitKilled";
    CityDataReader reader(path, command.payload);
    return readScriptObject(reader);
}

std::string decodeCityWaitForLock(const CityScriptCommand& command)
{
    if (command.opcode != 108) throw std::runtime_error("Expected the retail WaitForLock opcode.");
    const std::string path = "retail WaitForLock";
    CityDataReader reader(path, command.payload);
    return readScriptObject(reader);
}

std::string decodeCityDeferredDisable(const CityScriptCommand& command)
{
    if (command.opcode != 23) throw std::runtime_error("Expected retail deferred actor disable opcode.");
    const std::string path = "retail deferred actor disable";
    CityDataReader reader(path, command.payload);
    return readScriptObject(reader);
}

std::string decodeCityShopLock(const CityScriptCommand& command)
{
    if (command.opcode != 76 && command.opcode != 77)
        throw std::runtime_error("Expected a retail shop lock opcode.");
    const std::string path = "retail shop lock";
    CityDataReader reader(path, command.payload);
    return readScriptObject(reader);
}

std::string decodeCityExplodeVehicle(const CityScriptCommand& command)
{
    if (command.opcode != 106) throw std::runtime_error("Expected the retail vehicle explosion opcode.");
    const std::string path = scriptMapPath;
    CityDataReader reader(path, command.payload);
    return readScriptObject(reader);
}

CityAudioCue decodeCityScriptAudio(const CityScriptCommand& command)
{
    if (command.opcode < 60 || command.opcode > 63)
        throw std::runtime_error("Expected a retail audio opcode.");
    const std::string path = scriptMapPath;
    CityDataReader reader(path, command.payload);
    return readAudioCommand(reader, command.opcode, 0);
}

CityFade decodeCityScriptFade(const CityScriptCommand& command)
{
    if (command.opcode != 41 && command.opcode != 42)
        throw std::runtime_error("Expected a retail fade opcode.");
    const std::string path = scriptMapPath;
    CityDataReader reader(path, command.payload);
    return readFadeCommand(reader, command.opcode, 0);
}

CityScriptDialogue decodeCityScriptDialogue(const CityScriptCommand& command)
{
    if (command.opcode != 56) throw std::runtime_error("Expected a retail Dialog opcode.");
    const std::string path = scriptMapPath;
    CityDataReader reader(path, command.payload);
    return readDialogueCommand(reader);
}

uint32_t decodeCityMissionObjective(const CityScriptCommand& command)
{
    if (command.opcode != 66) throw std::runtime_error("Expected retail MissionObjective opcode.");
    const std::string path = scriptMapPath;
    CityDataReader reader(path, command.payload);
    return readMissionObjective(reader);
}

// The vehicle fields Vehicle::Load copies from a Structs::Car record into a placed car (an opening
// placement's car, OG-332 a SpawnPoint car metatype's).
void bindCityVehicleRecord(CityActor& placed, const CityVehicleDefinition& vehicle, CityAnimationLibraries& libraries)
{
    // OG-425: the record RetailVehicle loads for the CityRender player car (CityPlayback::drive).
    placed.vehicleRecord = vehicle;
    // Vehicle::Load copies the signed word at offset 128 into health.
    placed.vehicleHealth = vehicle.vehicleWords[(128 - 72) / 4];
    placed.vehicleMaxHealth = vehicle.vehicleWords[(156 - 72) / 4];
    // Vehicle::Load copies these fields into the offsets used by VehicleCamera::init.
    const auto vehicleWord = [&](uint32_t offset) {
        return static_cast<float>(vehicle.vehicleWords[(offset - 72) / 4]);
    };
    if (const auto profile = vehicleWord(124); profile >= 0 && profile < 4)
        placed.gearProfile = static_cast<unsigned>(profile);
    // Sound type 1 selects Vehicle::InitV6naSounds.
    if (vehicleWord(176) == 1 && vehicleWord(160) > 0)
        placed.v6EngineSpeedRange = vehicleWord(160);
    if (const auto distance = vehicleWord(152); distance > 0)
        placed.vehicleCamera = CityVehicleCamera{
            distance, vehicleWord(100), vehicleWord(144), vehicleWord(140),
            std::clamp(vehicleWord(164), 1.f, distance)};
    placed.vehicleDamageEnabled = (vehicle.objectFields[0] & 4) != 0;
    // Vehicle::Load copies the fixed-point field at offset 208 into the impact multiplier.
    placed.collisionDamageScale = vehicle.vehicleWords[(208 - 72) / 4] * (1.f / 65536);
    // Vehicle::Load decodes the travel limits, and Vehicle::CreateBody assigns one quarter of the mass to each wheel.
    const float mass = vehicleWord(148);
    if (mass > 0 && vehicleWord(104) > 0 && vehicleWord(160) > 0)
        placed.drive = CityVehicleDrive{mass, vehicleWord(104), vehicleWord(76), vehicleWord(160)};
    constexpr float fixed16 = 1.f / 65536;
    if (mass > 0 && vehicleWord(192) >= 0 && vehicleWord(180) >= 0 &&
        vehicleWord(160) >= 0 && vehicleWord(184) >= 0)
        placed.suspension = CityVehicleSuspension{mass * 0.25f, vehicleWord(192) * fixed16 * 1000,
            vehicleWord(180) * fixed16, vehicleWord(160) * 1000 / 3600, vehicleWord(184) * fixed16};
    constexpr std::array<uint32_t, 2> doorLibraryOffsets{132, 172};
    for (size_t side = 0; side < doorLibraryOffsets.size(); ++side) {
        const auto& path = vehicle.textFields.at(doorLibraryOffsets[side]);
        if (path.empty()) continue;
        placed.doorClips[side] = loadCityDoorClips(libraries, path); // OG-393: the load's one decode per name
        bindCityAnimationTracks(placed.doorClips[side], placed.model);
    }
    if (!placed.doorClips[0].empty() || !placed.doorClips[1].empty())
        placed.skins = readActorSkins(placed.model);
}

// The player's clips for a car (anim_ingame.bdae `library` over the player model).
void bindCityVehiclePlayerClips(const CityAnimationLibrary& library, const CityVehicleDefinition& vehicle, const CityScene& playerModel,
                                std::optional<CityAnimationClip>& seated,
                                std::optional<std::array<CityVehicleCharacterClips, 2>>& characterClips)
{
    // Vehicle::isLowVehicle 0x308ef1 over the Car text +108 that Vehicle::Load stores as enterAnim.
    const bool low = retailVehicleEnterAnimIsLow(vehicle.textFields.at(108));
    seated = readClip(library, &playerModel, low ? "car_seated_idle_low" : "car_seated_idle_hi");
    const std::string height = low ? "low_" : "hi_";
    auto& clips = characterClips.emplace();
    for (size_t side = 0; side < clips.size(); ++side) {
        const std::string suffix = side == 0 ? "left" : "right";
        clips[side] = {
            readClip(library, &playerModel, "car_open_door_" + suffix),
            readClip(library, &playerModel, "car_enter_car_" + height + suffix),
            readClip(library, &playerModel, "car_close_door_from_inside_" + height + suffix),
            readClip(library, &playerModel, "car_exit_" + height + suffix)
        };
    }
}

std::map<uint8_t, CitySpawnCar> loadCitySpawnCars(FileSystemBase& assets, const CityAssets& city,
                                                  const std::map<uint8_t, const CityActor*>& spawnActors,
                                                  const CityScene& playerModel, CityAnimationLibraries& libraries)
{
    const auto& library = *libraries.require(retailActorAnimationResource); // OG-389: the load's one decode
    std::map<uint8_t, CitySpawnCar> cars;
    for (const auto& [id, spawnActor] : spawnActors) {
        const auto definition = city.spawnMetatypes.find(id);
        if (definition == city.spawnMetatypes.end() || definition->second.objectType != 3) continue;
        if (!spawnActor || id >= city.metatypes.records.size())
            throw std::runtime_error("Missing retail spawn car metatype " + std::to_string(id));
        // GameObjectManager's SpawnPoint pool objects are Vehicle::Load'ed from the metatype's Structs::Car.
        const auto vehicle = readCityVehicleDefinition(city.metatypes.records[id]);
        auto& car = cars[id];
        car.actor = *spawnActor;
        car.actor.radioStation = vehicle.radioStation;
        bindCityVehicleRecord(car.actor, vehicle, libraries);
        car.actor.vehicleMetatype = id; // OG-425: GetMetatypeFromName of the record's name
        bindCityVehiclePlayerClips(library, vehicle, playerModel, car.seated, car.clips);
    }
    return cars;
}

CityOpening loadCityOpening(FileSystemBase& assets, const CityAssets& city, RetailLanguage language,
                            CityAnimationLibraries& libraries)
{
    const CityScriptMap scripts(assets);
    // OG-459: the opening, postFight (below), the CityPayphoneRoute and the MissionCheckpoint are built in place on
    // the heap: Debug gives every local and temporary its own stack slot, and these four (72-79 KiB each) made most
    // of a 432 KiB frame. The opening is moved out at the return (Debug already moved it; there is no NRVO at /Od).
    const std::unique_ptr<CityOpening> openingOwner(new CityOpening);
    auto& opening = *openingOwner;
    struct NamedMove {
        std::string first;
        std::string second;
        uint32_t startMs;
        uint32_t durationMs;
    };
    std::vector<NamedMove> moves;
    std::vector<NamedMove> payphoneMoves;
    std::vector<NamedMove> postFightMoves;
    std::vector<NamedMove> nextMissionMoves;
    std::vector<NamedMove> pierMoves;
    std::vector<NamedMove> shopMoves;
    std::vector<NamedMove> lcClosingMoves;
    std::vector<NamedMove> postLcMoves;
    std::vector<NamedMove> postLcAmbushMoves, postLcConfrontationMoves, postLcPhoneMoves, postLcFightIntroMoves, locoNextMoves, locoCooperMoves, cooperNextMoves, cooperArrivalMoves, cooperClosingMoves, brawlNextMoves, basketballMoves;
    std::vector<NamedMove> basketballClosingMoves, postBasketballMoves, postBasketballAmbushMoves, repairArrivalMoves, deliveryMoves, elToroMoves, elToroArrivalMoves, elToroInterludeMoves, elToroDepartureMoves, elToroClosingMoves, vanIntroMoves, vanBriefingMoves, vanArrivalMoves, vanReentryMoves, vanSecondArrivalMoves, vanHandshakeMoves, vanHandshakeBriefingMoves, vanThirdArrivalMoves, vanPoliceMoves;
    std::vector<CityFade> payphoneFades;
    struct ActorPlacement {
        std::string marker;
        std::string actor;
        uint32_t startMs;
    };
    std::vector<ActorPlacement> placements;
    std::map<std::string, uint32_t> disabledActors;
    struct AnimationCommand {
        std::string first;
        std::string loop;
        std::string actor;
        uint32_t startMs;
    };
    std::vector<AnimationCommand> animations;
    std::vector<AnimationCommand> payphoneAnimations;
    std::vector<AnimationCommand> postFightAnimations;
    std::vector<AnimationCommand> nextMissionAnimations;
    std::vector<AnimationCommand> pierAnimations;
    std::vector<AnimationCommand> lcClosingAnimations;
    std::vector<AnimationCommand> postLcAnimations;
    std::vector<AnimationCommand> postLcAmbushAnimations, postLcConfrontationAnimations, postLcPhoneAnimations, postLcFightIntroAnimations, locoNextAnimations, cooperNextAnimations, cooperArrivalAnimations, cooperClosingAnimations, brawlNextAnimations;
    std::vector<AnimationCommand> postBasketballAnimations, postBasketballAmbushAnimations, deliveryAnimations, elToroAnimations, elToroArrivalAnimations, elToroInterludeAnimations, elToroDepartureAnimations, elToroClosingAnimations, vanIntroAnimations, vanArrivalAnimations, vanSecondArrivalAnimations, vanHandshakeAnimations, vanPoliceAnimations;
    struct MotionCommand {
        uint32_t time;
        std::string actor;
        std::string marker;
        bool running;
        bool followsPath;
    };
    std::vector<MotionCommand> pierMotions, shopMotions, lcClosingMotions, postLcMotions, postLcAmbushMotions, postLcTailMotions, postLcConfrontationMotions, cooperArrivalMotions, postBasketballAmbushMotions, elToroArrivalMotions, elToroDepartureMotions, elToroClosingMotions, vanArrivalMotions, vanSecondArrivalMotions, vanProtectionMotions, vanHandshakeMotions;
    struct VehicleDriveCommand {
        uint32_t time;
        std::string actor, marker;
        int32_t speedKmh = 0;
    };
    std::vector<VehicleDriveCommand> postLcAmbushDrives, locoCooperDrives;
    const auto readCinematicAnimation = [](CityDataReader& command, uint32_t opcode, uint32_t time) {
        auto cue = readActorAnimation(command, opcode);
        // Retail scripts differ from anim_ingame.bdae in the casing of these names.
        const auto normalize = [](std::string name) {
            if (name == "cut_cellphoneTalk_idle") return std::string("cut_cellphonetalk_idle");
            if (name == "cut_gesture_pointFront") return std::string("cut_gesture_pointfront");
            if (name == "cut_gesture_comeHere") return std::string("cut_gesture_comehere");
            if (name == "cut_gesture_pointRight") return std::string("cut_gesture_pointright");
            return name;
        };
        return AnimationCommand{normalize(cue.first), normalize(cue.loop.value_or(cue.first)), cue.actor, time};
    };
    struct DialogueCommand {
        uint32_t startMs;
        uint32_t durationMs;
        uint32_t textId;
        int32_t portrait;
    };
    std::vector<DialogueCommand> dialogue;
    std::vector<DialogueCommand> payphoneDialogue;
    std::vector<DialogueCommand> postFightDialogue;
    std::vector<DialogueCommand> nextMissionDialogue;
    std::vector<DialogueCommand> pierDialogue;
    std::vector<DialogueCommand> shopDialogue;
    std::vector<DialogueCommand> lcClosingDialogue;
    std::vector<DialogueCommand> postLcDialogue;
    std::vector<DialogueCommand> postLcAmbushDialogue, postLcConfrontationDialogue, postLcPhoneDialogue, postLcFightIntroDialogue, locoNextDialogue, locoCooperDialogue, cooperNextDialogue, cooperArrivalDialogue, cooperClosingDialogue, brawlNextDialogue, basketballDialogue;
    std::vector<DialogueCommand> basketballClosingDialogue, postBasketballDialogue, postBasketballAmbushDialogue, postBasketballBriefingDialogue, repairArrivalDialogue, deliveryDialogue, elToroDialogue, elToroArrivalDialogue, elToroInterludeDialogue, elToroDepartureDialogue, elToroClosingDialogue, vanIntroDialogue, vanBriefingDialogue, vanArrivalDialogue, vanReentryDialogue, vanSecondArrivalDialogue, vanHandshakeDialogue, vanHandshakeBriefingDialogue, vanThirdArrivalDialogue, vanPoliceDialogue;
    std::vector<CityAudioCue> payphoneAudio;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> payphonePlacements;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> postFightPlacements;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> nextMissionPlacements;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> pierPlacements;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> shopPlacements;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> lcClosingPlacements;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> postLcPlacements;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> postLcAmbushPlacements, postLcConfrontationPlacements, postLcPhonePlacements, postLcFightIntroPlacements, locoNextPlacements, locoCooperPlacements, cooperNextPlacements, cooperArrivalPlacements, cooperClosingPlacements, brawlNextPlacements, basketballPlacements;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> basketballClosingPlacements, postBasketballPlacements, postBasketballApproach, postBasketballAmbushPlacements, repairArrivalPlacements, deliveryPlacements, elToroPlacements, elToroArrivalPlacements, elToroInterludePlacements, elToroDeparturePlacements, elToroClosingPlacements, vanIntroPlacements, vanBriefingPlacements, vanArrivalPlacements, vanReentryPlacements, vanSecondArrivalPlacements, vanHandshakePlacements, vanHandshakeBriefingPlacements, vanThirdArrivalPlacements, vanPolicePlacements;
    struct TutorialCommand {
        uint32_t startMs;
        uint32_t title;
        uint32_t text;
    };
    std::vector<TutorialCommand> tutorials;
    std::string checkpointName;
    std::string vehicleName;
    std::string payphoneName, departureName;
    uint32_t vehicleMs = 0, departureMs = 0;
    std::optional<uint32_t> payphoneObjectiveId;
    std::optional<uint32_t> openingMissionId;
    float departureRadius = 0;
    bool clearConditionsOnDeparture = false;
    uint32_t checkpointMs = 0;
    std::set<std::string> names;
    std::string previous;
    uint32_t elapsed = 0;
    const std::unique_ptr<CityPostFightScene> postFightOwner(new CityPostFightScene);
    auto& postFight = *postFightOwner;
    std::string previousCinematicShot;
    std::optional<uint32_t> nextMissionObjectiveId;
    std::string weaponShopEntrance;
    std::vector<NamedMove> vanFourthArrivalMoves;
    std::vector<DialogueCommand> vanFourthArrivalDialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> vanFourthArrivalPlacements;
    std::vector<AnimationCommand> vanFourthArrivalAnimations;
    std::vector<MotionCommand> vanFourthArrivalMotions;
    std::vector<NamedMove> script19Moves;
    std::vector<DialogueCommand> script19Dialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script19Placements;
    std::vector<AnimationCommand> script19Animations;
    std::vector<NamedMove> script19ArrivalMoves;
    std::vector<DialogueCommand> script19ArrivalDialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script19ArrivalPlacements;
    std::vector<AnimationCommand> script19ArrivalAnimations;
    std::vector<MotionCommand> script19ArrivalMotions;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script19SecondFightPlacements;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script19ThirdFightPlacements;
    std::vector<NamedMove> script19ClosingMoves;
    std::vector<DialogueCommand> script19ClosingDialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script19ClosingPlacements;
    std::vector<AnimationCommand> script19ClosingAnimations;
    std::vector<MotionCommand> script19ClosingMotions;
    std::vector<NamedMove> script20Moves;
    std::vector<DialogueCommand> script20Dialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script20Placements;
    std::vector<AnimationCommand> script20Animations;
    std::vector<NamedMove> script20ArrivalMoves;
    std::vector<DialogueCommand> script20ArrivalDialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script20ArrivalPlacements;
    std::vector<AnimationCommand> script20ArrivalAnimations;
    std::vector<MotionCommand> script20ArrivalMotions;
    std::vector<NamedMove> script20InterludeMoves;
    std::vector<DialogueCommand> script20InterludeDialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script20InterludePlacements;
    std::vector<AnimationCommand> script20InterludeAnimations;
    std::vector<MotionCommand> script20InterludeMotions;
    std::vector<NamedMove> script20RetreatMoves;
    std::vector<DialogueCommand> script20RetreatDialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script20RetreatPlacements;
    std::vector<AnimationCommand> script20RetreatAnimations;
    std::vector<MotionCommand> script20RetreatMotions;
    std::vector<NamedMove> script32Moves;
    std::vector<DialogueCommand> script32Dialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script32Placements;
    std::vector<AnimationCommand> script32Animations;
    std::vector<MotionCommand> script32Motions;
    std::vector<NamedMove> script33Moves;
    std::vector<DialogueCommand> script33Dialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script33Placements;
    std::vector<AnimationCommand> script33Animations;
    std::vector<MotionCommand> script33Motions;
    std::vector<NamedMove> script33RaceMoves;
    std::vector<DialogueCommand> script33RaceDialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script33RacePlacements;
    std::vector<AnimationCommand> script33RaceAnimations;
    std::string raceCourseName;
    std::vector<NamedMove> script33ClosingMoves;
    std::vector<DialogueCommand> script33ClosingDialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script33ClosingPlacements;
    std::vector<AnimationCommand> script33ClosingAnimations;
    std::vector<NamedMove> script36Moves, script36ArrivalMoves;
    std::vector<DialogueCommand> script36Dialogue, script36ArrivalDialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script36Placements, script36ArrivalPlacements;
    std::vector<AnimationCommand> script36Animations, script36ArrivalAnimations;
    std::vector<MotionCommand> script36Motions, script36ArrivalMotions, script36DebriefMotions;
    std::vector<NamedMove> script36DebriefMoves;
    std::vector<DialogueCommand> script36DebriefDialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script36DebriefPlacements;
    std::vector<AnimationCommand> script36DebriefAnimations;
    std::vector<NamedMove> script36ReinforcementMoves;
    std::vector<DialogueCommand> script36ReinforcementDialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script36ReinforcementPlacements;
    std::vector<AnimationCommand> script36ReinforcementAnimations;
    std::vector<MotionCommand> script36ReinforcementMotions;
    std::vector<NamedMove> script36ClosingMoves;
    std::vector<DialogueCommand> script36ClosingDialogue;
    std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script36ClosingPlacements;
    std::vector<AnimationCommand> script36ClosingAnimations;
    std::vector<MotionCommand> script36ClosingMotions;
    const auto readCinematic = [&](const auto& read, CityDataReader& stream, uint32_t remaining, unsigned depth,
                                   CityMissionCinematic& scene, auto& moves, auto& lines,
                                   auto& placements, std::vector<AnimationCommand>* animations,
                                   std::vector<MotionCommand>* motions,
                                   CityPostFightScene* postFightTail, uint32_t stopOpcode,
                                   std::vector<VehicleDriveCommand>* drives = nullptr,
                                   CityPostFightScene::MissionCheckpoint* cooperHandoff = nullptr,
                                   bool captureDeferredDisables = false,
                                   std::vector<uint8_t>* captureProtection = nullptr,
                                   std::optional<uint32_t>* captureVanEntry = nullptr,
                                   std::optional<int32_t>* captureWanted = nullptr) -> void {
        if (depth > 8) throw std::runtime_error("Invalid retail cinematic script nesting.");
        // OG-180: the scene's entrance, from the command the scene starts at.
        if (!depth && !scene.entrance && remaining) scene.entrance = scripts.sceneEntrance(stream.position());
        for (uint32_t i = 0; i < remaining; ++i) {
            const auto position = stream.position();
            auto command = stream.record();
            const auto opcode = command.integer();
            const auto time = scene.durationMs;
            uint32_t duration = 0;
            // OG-413: a command after a WaitForStop at the wait's own time (other than a Wait, another
            // WaitForStop or a child script call, whose own commands are checked) would keep its pre-wait time.
            if (!scene.stopWaits.empty() && scene.stopWaits.back().timeMs == time && opcode != 57 && opcode != 5 &&
                opcode != 1)
                scene.stopWaits.back().entryAtTime = true;
            // OG-416: the entries such a command adds, counted for every WaitForStop at this time
            // (StopWait::after), so that bindCityStopWaits moves them with the wait.
            const bool afterStopWait = opcode != 5 && opcode != 1 &&
                std::any_of(scene.stopWaits.begin(), scene.stopWaits.end(), [&](const auto& wait) { return wait.timeMs == time; });
            const std::array<size_t, 8> sizesBefore{moves.size(), lines.size(), placements.size(),
                drives ? drives->size() : 0, scene.fades.size(), scene.audio.size(), scene.deferredDisables.size(),
                scene.blockingTutorials.size()};
            const auto animationsBefore = animations ? animations->size() : 0;
            // OG-505: CinematicStart (15) / CinematicEnd (16) at this scene time, at any depth (a PlayScript child
            // holds the 16 of several scenes). A scene the port plays as one timeline cinematic holds at most one
            // section (OG-502 review); a second would need its own setState(1) / (3) pair.
            // A stop command 15 starts the next scene, not this one.
            if (opcode == 16 || (opcode == 15 && (depth || postFightTail || stopOpcode != 15))) {
                auto& marker = opcode == 15 ? scene.cinematicStart : scene.cinematicEnd;
                if (marker)
                    throw std::runtime_error("unported: a second Cinematic" + std::string(opcode == 15 ? "Start" : "End") +
                                             " in one retail timeline cinematic.");
                marker = CityMissionCinematic::CinematicCommand{time, scene.pathWaits.size(), scene.stopWaits.size()};
            }
            if (opcode == 1) {
                const auto script = command.integer();
                command.finish();
                if (!depth) scene.nextScript = script;
                auto child = scripts.script(script);
                const auto commands = child.integer();
                read(read, child, commands, depth + 1, scene, moves, lines, placements, animations, motions,
                     postFightTail, stopOpcode, drives, cooperHandoff, captureDeferredDisables, captureProtection, captureVanEntry, captureWanted);
                continue;
            }
            if (!depth && postFightTail && opcode == 3) {
                postFightTail->unlockedScript = command.integer();
                command.finish();
                // OG-496: the weapon limits run after the UnlockScript in the same command run.
                const auto [stopScript, stopIndex] = scripts.commandAt(position);
                for (const auto& [index, weapon] : scripts.weaponLimitsAfter(stopScript, stopIndex)) {
                    CityMissionCinematic::WeaponLimit limit{time, weapon, stopScript, index, scene.pathWaits.size(),
                                                            scene.stopWaits.size()};
                    limit.atEnd = true;
                    scene.weaponLimits.push_back(limit);
                }
                return;
            }
            if (!depth && !postFightTail && opcode == stopOpcode) {
                // OG-496: the weapon limits run after the scene's stop command in the same command run.
                const auto [stopScript, stopIndex] = scripts.commandAt(position);
                for (const auto& [index, weapon] : scripts.weaponLimitsAfter(stopScript, stopIndex)) {
                    CityMissionCinematic::WeaponLimit limit{time, weapon, stopScript, index, scene.pathWaits.size(),
                                                            scene.stopWaits.size()};
                    limit.atEnd = true;
                    scene.weaponLimits.push_back(limit);
                }
                if (opcode == 89 && cooperHandoff) {
                    auto payload = command.remainingBytes();
                    if (readScriptObject(command) != cooperHandoff->targetVehicle)
                        throw std::runtime_error("Retail script 27 requires a different starter vehicle.");
                    cooperHandoff->cooperNextDriveCommands.emplace_back(opcode, std::move(payload));
                } else if (opcode == 66) nextMissionObjectiveId = readMissionObjective(command);
                else if (opcode == 76) weaponShopEntrance = readScriptObject(command);
                else if (opcode == 102) raceCourseName = readScriptObject(command);
                else if (opcode == 3) {
                    scene.nextScript = command.integer();
                    command.finish();
                }
                else command.finish();
                return;
            }
            if (opcode == 12) {
                const auto cue = readCameraCommand(command, opcode);
                const auto& shot = *cue.scene;
                const auto blend = static_cast<uint32_t>(std::max(0, cue.transitionMs));
                names.insert(shot);
                moves.push_back({blend && !previousCinematicShot.empty() ? previousCinematicShot : shot,
                                          shot, time, blend});
                previousCinematicShot = shot;
            } else if (opcode == 13) {
                const auto cue = readCameraCommand(command, opcode);
                if (!scene.followCameraTransitionMs || cue.transitionMs > 0) {
                    scene.followCameraMs = time;
                    scene.followCameraTransitionMs = static_cast<uint32_t>(std::max(cue.transitionMs, 0));
                }
            } else if (opcode == 21 || opcode == 22 || opcode == 24) {
                placements.emplace_back(time, readActorPlacement(command, opcode));
            } else if (opcode == 23 && (drives || captureDeferredDisables)) {
                scene.deferredDisables.emplace_back(time, readScriptObject(command));
            } else if (opcode == 23 && stopOpcode == 67) {
                placements.emplace_back(time, CityScriptActorPlacement{
                    CityScriptActorAction::disable, readScriptObject(command), {}});
            } else if ((opcode == 25 || opcode == 26 || opcode == 34 || opcode == 35) && motions) {
                auto movement = readActorMovement(command, opcode);
                using Action = CityScriptActorMovement::Action;
                const bool running = movement.action == Action::runTo || movement.action == Action::runPath;
                const bool followsPath = movement.action == Action::runPath || movement.action == Action::walkPath;
                motions->push_back({time, std::move(movement.actor), std::move(movement.target), running, followsPath});
            } else if (opcode == 70 && captureProtection) {
                const auto payload = command.remainingBytes();
                const auto protection = readMissionCondition(command, opcode);
                if (!protection || protection->target != "aCooper_00" ||
                    (!captureProtection->empty() && *captureProtection != payload))
                    throw std::runtime_error("Invalid retail script 30 Cooper protection.");
                *captureProtection = payload;
            } else if (opcode == 70 && cooperHandoff) {
                auto payload = command.remainingBytes();
                const auto protection = readMissionCondition(command, opcode);
                if (!protection || protection->target != cooperHandoff->targetVehicle)
                    throw std::runtime_error("Retail script 27 protects a different vehicle.");
                cooperHandoff->cooperNextDriveCommands.emplace_back(opcode, std::move(payload));
            } else if (opcode == 52 && drives) {
                drives->push_back({time, command.string(), command.string()});
                command.finish();
            } else if (opcode == 53 && drives) {
                const auto actor = command.string();
                const auto speed = command.signedInteger();
                command.finish();
                const auto drive = std::find_if(drives->rbegin(), drives->rend(), [&](const auto& cue) {
                    return cue.actor == actor && cue.time == time;
                });
                if (drive == drives->rend() || speed <= 0)
                    throw std::runtime_error("Invalid retail cinematic vehicle speed for " + actor);
                drive->speedKmh = speed;
            } else if (opcode == 6 || opcode == 7) {
                auto cue = readCinematicAnimation(command, opcode, time);
                if (animations) animations->push_back(std::move(cue));
            } else if (opcode == 38 && captureVanEntry) {
                if (command.string() != "Player" || command.string() != "aVan_00" || *captureVanEntry)
                    throw std::runtime_error("Invalid retail script 31 van entry cue.");
                command.finish();
                *captureVanEntry = time;
            } else if (opcode == 97 && captureWanted) {
                *captureWanted = command.signedInteger();
                command.finish();
            } else if (opcode == 49) {
                // OG-409: WaitPathEnded 0x33ab38 (CityMissionCinematic::pathWaits).
                if (!motions)
                    throw std::runtime_error("unported: WaitPathEnded 0x0033ab38 in a cinematic without actor motions.");
                scene.pathWaits.push_back({time, readScriptObject(command), motions->size(), scene.fades.size(),
                                           scene.audio.size(), scene.blockingTutorials.size()});
            } else if (opcode == 5) {
                // OG-413: WaitForStop 0x33b6be (CityMissionCinematic::stopWaits). Only scenes that
                // bindCityStopWaits binds hold it; see MISSIONS.md OG-413 for the others.
                const auto [script, index] = scripts.commandAt(position);
                scene.stopWaits.push_back({time, readScriptObject(command),
                                           motions ? motions->size() : std::numeric_limits<size_t>::max(), false,
                                           script, index});
            } else if (opcode == 112) {
                // OG-409: blocking ShowTutorial 0x339dbc (CityMissionCinematic::blockingTutorials).
                const auto tutorial = readScriptTutorial(command);
                scene.blockingTutorials.push_back({time, tutorial.title, tutorial.text, {}});
            } else if (opcode == 41 || opcode == 42) {
                const auto fade = readFadeCommand(command, opcode, time);
                scene.fades.push_back(fade);
                duration = fade.durationMs;
            } else if (opcode == 57) {
                duration = command.integer();
                command.finish();
            } else if (opcode == 56) {
                const auto cue = readDialogueCommand(command);
                lines.push_back({time, static_cast<uint32_t>(std::max(0, cue.durationMs)),
                                             cue.textId, cue.speaker});
            } else if (opcode >= 60 && opcode <= 63) {
                scene.audio.push_back(readAudioCommand(command, opcode, time));
            } else if (opcode == 107 && animations) {
                animations->push_back({"move_idle_to_dead", "move_dead_idle", readScriptObject(command), time});
            } else if (opcode == 85) {
                auto payload = command.remainingBytes();
                readScriptObject(command);
                scene.killTags.push_back(std::move(payload));
            } else if (opcode == 80 || opcode == 81) {
                // OG-496: LimitToWeapon (80, 0x33a67c) / its release (81, 0x33a64c).
                const auto weapon = opcode == 80 ? command.signedInteger() : -1;
                command.finish();
                const auto [script, index] = scripts.commandAt(position);
                scene.weaponLimits.push_back({time, weapon, script, index, scene.pathWaits.size(), scene.stopWaits.size()});
            } else if (opcode == 82) {
                auto actor = command.string();
                const auto weaponType = command.signedInteger();
                command.finish();
                scene.npcWeapons.insert_or_assign(std::move(actor), weaponType);
            } else if (opcode == 67 && (!postFightTail || !depth)) {
                command.finish();
                scene.missionOverMs = time;
            }
            if (afterStopWait) {
                const std::array<size_t, 8> sizesAfter{moves.size(), lines.size(), placements.size(),
                    drives ? drives->size() : 0, scene.fades.size(), scene.audio.size(), scene.deferredDisables.size(),
                    scene.blockingTutorials.size()};
                for (auto& wait : scene.stopWaits) {
                    if (wait.timeMs != time) continue;
                    auto& after = wait.after;
                    after.cameras += static_cast<uint32_t>(sizesAfter[0] - sizesBefore[0]);
                    after.dialogue += static_cast<uint32_t>(sizesAfter[1] - sizesBefore[1]);
                    after.placements += static_cast<uint32_t>(sizesAfter[2] - sizesBefore[2]);
                    after.drives += static_cast<uint32_t>(sizesAfter[3] - sizesBefore[3]);
                    after.fades += static_cast<uint32_t>(sizesAfter[4] - sizesBefore[4]);
                    after.audio += static_cast<uint32_t>(sizesAfter[5] - sizesBefore[5]);
                    after.disables += static_cast<uint32_t>(sizesAfter[6] - sizesBefore[6]);
                    after.tutorials += static_cast<uint32_t>(sizesAfter[7] - sizesBefore[7]);
                    if (animations)
                        for (size_t k = animationsBefore; k < animations->size(); ++k) ++after.animations[(*animations)[k].actor];
                    if (opcode == 13 && scene.followCameraMs == time) ++after.followCamera;
                    if (opcode == 67 && scene.missionOverMs == time) ++after.missionOver;
                }
            }
            if (duration > UINT32_MAX - time)
                throw std::runtime_error("Retail cinematic timeline overflow.");
            scene.durationMs += duration;
        }
        if (!depth) throw std::runtime_error("Missing retail cinematic handoff.");
    };
    std::optional<std::tuple<uint32_t, std::string, std::string>> payphoneWalk;
    uint32_t payphoneGameplayFadeMs = 0;
    std::optional<uint32_t> fightObjectiveId;
    std::optional<CityScriptTutorial> fightTutorial;
    std::vector<uint8_t> fightBlinkPayload;
    std::vector<uint8_t> fightLockPayload;
    std::vector<uint8_t> fightAttackPayload;
    std::map<std::string, int32_t, std::less<>> payphoneNpcWeapons; // OG-422: script 17's 82 NPCWeapon
    std::vector<uint8_t> fightKilledPayload;
    std::vector<uint8_t> fightDisablePayload;
    std::optional<uint32_t> payphoneCinematicStartMs, payphoneCinematicEndMs; // OG-505
    const auto readPayphoneCinematic = [&](CityDataReader& stream, uint32_t remaining) {
        uint32_t cinematicMs = 0;
        std::string previousShot;
        for (uint32_t i = 0; i < remaining; ++i) {
            auto command = stream.record();
            const auto opcode = command.integer();
            if (opcode == 15) { // OG-505: CinematicStart 0x33b614 at this payphone cinematic time.
                if (payphoneCinematicStartMs)
                    throw std::runtime_error("unported: a second CinematicStart in the retail payphone cinematic.");
                payphoneCinematicStartMs = cinematicMs;
            }
            if (opcode == 16) { // Leave the mission cinematic.
                if (!payphoneCinematicStartMs)
                    throw std::runtime_error("unported: the retail payphone cinematic leaves before its CinematicStart.");
                payphoneCinematicEndMs = cinematicMs;
                command.finish();
                bool followCamera = false;
                for (++i; i < remaining; ++i) {
                    auto handoff = stream.record();
                    const auto handoffOpcode = handoff.integer();
                    if (handoffOpcode == 13) {
                        readCameraCommand(handoff, handoffOpcode);
                        followCamera = true;
                    } else if (handoffOpcode == 24) {
                        payphonePlacements.emplace_back(cinematicMs, readActorPlacement(handoff, handoffOpcode));
                    } else if (handoffOpcode == 7) {
                        const auto cue = readActorAnimation(handoff, handoffOpcode);
                        payphoneAnimations.push_back({cue.first, cue.loop.value_or(cue.first), cue.actor, cinematicMs});
                    } else if (handoffOpcode == 41 && followCamera) {
                        payphoneGameplayFadeMs = readFadeCommand(handoff, handoffOpcode, 0).durationMs;
                        if (remaining - i < 9)
                            throw std::runtime_error("Missing retail payphone fight objective and tutorial.");
                        auto objective = stream.record();
                        auto tutorial = stream.record();
                        if (objective.integer() != 66 || tutorial.integer() != 47)
                            throw std::runtime_error("Invalid retail payphone fight objective and tutorial.");
                        fightObjectiveId = readMissionObjective(objective);
                        fightTutorial = readScriptTutorial(tutorial);
                        auto blink = stream.record();
                        auto lock = stream.record();
                        auto attack = stream.record();
                        if (blink.integer() != 111 || lock.integer() != 108 || attack.integer() != 29)
                            throw std::runtime_error("Invalid retail payphone lock sequence.");
                        fightBlinkPayload = blink.remainingBytes();
                        fightLockPayload = lock.remainingBytes();
                        readScriptObject(lock);
                        fightAttackPayload = attack.remainingBytes();
                        readActorAttack(attack);
                        auto killed = stream.record();
                        if (killed.integer() != 87) throw std::runtime_error("Missing retail fight WaitKilled.");
                        fightKilledPayload = killed.remainingBytes();
                        readScriptObject(killed);
                        auto hideTutorial = stream.record();
                        auto disable = stream.record();
                        if (hideTutorial.integer() != 48 || disable.integer() != 23)
                            throw std::runtime_error("Invalid retail fight cleanup.");
                        hideTutorial.finish();
                        fightDisablePayload = disable.remainingBytes();
                        readScriptObject(disable);
                        readCinematic(readCinematic, stream, remaining - i - 9, 0, postFight,
                                      postFightMoves, postFightDialogue, postFightPlacements,
                                      &postFightAnimations, nullptr, &postFight, 3);
                        return cinematicMs;
                    } else if (handoffOpcode == 66) {
                        break;
                    }
                }
                throw std::runtime_error("Missing retail payphone gameplay reveal.");
            }
            uint32_t duration = 0;
            if (opcode == 12) {
                const auto cue = readCameraCommand(command, opcode);
                const auto& shot = *cue.scene;
                const auto blend = static_cast<uint32_t>(std::max(0, cue.transitionMs));
                names.insert(shot);
                payphoneMoves.push_back({blend && !previousShot.empty() ? previousShot : shot, shot,
                                         cinematicMs, blend});
                previousShot = shot;
            } else if (opcode == 21 || opcode == 22 || opcode == 24) {
                payphonePlacements.emplace_back(cinematicMs, readActorPlacement(command, opcode));
            } else if (opcode == 25) {
                auto actor = command.string();
                auto marker = command.string();
                command.finish();
                if (payphoneWalk) throw std::runtime_error("Unexpected second retail payphone walk.");
                payphoneWalk.emplace(cinematicMs, std::move(actor), std::move(marker));
            } else if (opcode == 6 || opcode == 7) {
                payphoneAnimations.push_back(readCinematicAnimation(command, opcode, cinematicMs));
            } else if (opcode == 41 || opcode == 42) {
                const auto fade = readFadeCommand(command, opcode, cinematicMs);
                payphoneFades.push_back(fade);
                duration = fade.durationMs;
            } else if (opcode == 57) {
                duration = command.integer();
                command.finish();
            } else if (opcode == 56) {
                const auto cue = readDialogueCommand(command);
                payphoneDialogue.push_back({cinematicMs, static_cast<uint32_t>(std::max(0, cue.durationMs)),
                                            cue.textId, cue.speaker});
            } else if (opcode >= 60 && opcode <= 63) {
                payphoneAudio.push_back(readAudioCommand(command, opcode, cinematicMs));
            } else if (opcode == 82) {
                // OG-422: NPCWeapon 0x33a616 (Structs::NPCWeapon::Read 0x33d8f5: the object, the weapon type).
                auto actor = command.string();
                const auto weaponType = command.signedInteger();
                command.finish();
                payphoneNpcWeapons.insert_or_assign(std::move(actor), weaponType);
            }
            if (duration > UINT32_MAX - cinematicMs)
                throw std::runtime_error("Retail payphone cinematic timeline overflow.");
            cinematicMs += duration;
        }
        throw std::runtime_error("Missing retail payphone cinematic end.");
    };
    uint32_t payphoneCinematicMs = 0;
    const auto advance = [&](uint32_t duration) {
        if (duration > UINT32_MAX - elapsed) throw std::runtime_error("Retail intro timeline overflow.");
        elapsed += duration;
    };
    const auto readTrack = [&](const auto& read, uint32_t index, unsigned depth, bool linked) -> void {
        if (depth > 8) throw std::runtime_error("Invalid retail intro script call.");
        auto stream = scripts.script(index);
        const auto count = stream.integer();
        for (uint32_t j = 0; j < count; ++j) {
            auto command = stream.record();
            const auto commandType = command.integer();
            switch (commandType) {
            case 12: {  // CamSet
                const auto cue = readCameraCommand(command, commandType);
                const auto& camera = *cue.scene;
                const auto duration = static_cast<uint32_t>(std::max(0, cue.transitionMs));
                names.insert(camera);
                moves.push_back({duration && !previous.empty() ? previous : camera, camera, elapsed, duration});
                previous = camera;
                break;
            }
            case 21:  // Enable
            case 24: { // MoveTo
                if (linked) {
                    auto cue = readActorPlacement(command, commandType);
                    placements.push_back({std::move(cue.marker), std::move(cue.actor), elapsed});
                }
                break;
            }
            case 6:   // SetAnim
            case 7:   // SetAnim2
                if (linked) {
                    auto cue = readActorAnimation(command, commandType);
                    if (std::any_of(placements.begin(), placements.end(),
                                    [&](const ActorPlacement& placement) { return placement.actor == cue.actor; }))
                        animations.push_back({cue.first, cue.loop.value_or(cue.first), std::move(cue.actor), elapsed});
                }
                break;
            case 22:  // Disable
                if (linked) {
                    auto cue = readActorPlacement(command, commandType);
                    disabledActors.try_emplace(std::move(cue.actor), elapsed);
                }
                break;
            case 13:  // CamDefault
                if (linked) {
                    const auto cue = readCameraCommand(command, commandType);
                    opening.followCameraMs = elapsed;
                    opening.followCameraBlendMs = static_cast<uint32_t>(std::max(0, cue.transitionMs));
                }
                break;
            case 1:   // PlayScript
                if (linked) {
                    const auto subscript = command.integer();
                    command.finish();
                    read(read, subscript, depth + 1, true);
                    if (depth == 0 && opening.followCameraMs && !opening.movementMs)
                        opening.movementMs = elapsed;
                }
                break;
            case 47: { // ShowTutorial
                const auto tutorial = readScriptTutorial(command);
                if (depth == 0 && opening.movementMs)
                    tutorials.push_back({elapsed, tutorial.title, tutorial.text});
                break;
            }
            case 70: // ProtectCar.
                if (linked && depth == 0) {
                    auto condition = readMissionCondition(command, commandType);
                    opening.vehicleProtection = CityOpening::VehicleProtection{
                        elapsed, std::move(condition->target), condition->argument};
                }
                break;
            case 68: // MissionClearConditions.
                command.finish();
                if (linked && depth == 0 && !departureName.empty()) clearConditionsOnDeparture = true;
                break;
            case 89:  // WaitStolen
                if (depth == 0 && !checkpointName.empty() && tutorials.size() == 2) {
                    vehicleName = readScriptObject(command);
                    vehicleMs = elapsed;
                }
                break;
            case 101: // WaitEscape
                if (depth == 0 && !vehicleName.empty()) {
                    auto escape = readWaitEscape(command);
                    departureName = std::move(escape.target);
                    departureRadius = static_cast<float>(escape.distanceCm);
                    departureMs = elapsed;
                }
                break;
            case 66:  // MissionObjective
                if (linked && depth == 0 && !departureName.empty())
                    payphoneObjectiveId = readMissionObjective(command);
                break;
            case 65: // MissionStart
                if (linked && depth == 0 && !openingMissionId) {
                    openingMissionId = command.integer();
                    command.finish();
                }
                break;
            case 64:  // WaitCheckpoint
                if (depth == 0 && opening.movementMs) {
                    if (!checkpointName.empty()) {
                        payphoneName = command.string();
                        command.finish();
                        if (j + 1 >= count)
                            throw std::runtime_error("Missing StopObject after the retail payphone checkpoint.");
                        // StopObject(Player) (opcode 99): PlayerTest::Stop 0x301a3c stops the player and
                        // the car; it is no exit. The exit is the cinematic's MoveTo(Player), below
                        // (ScriptManager::moveObject -> PlayerTest::teleportTo; CityCinematicPlacement).
                        auto stop = stream.record();
                        const auto stopOpcode = stop.integer();
                        if (stopOpcode != 99 || decodeCityStopObject({stopOpcode, stop.remainingBytes()}) != "Player")
                            throw std::runtime_error("Invalid StopObject after the retail payphone checkpoint.");
                        payphoneCinematicMs = readPayphoneCinematic(stream, count - j - 2);
                        return;
                    }
                    checkpointName = command.string();
                    command.finish();
                    checkpointMs = elapsed;
                }
                break;
            case 41:   // FadeIn
            case 42: { // FadeOut
                const auto fade = readFadeCommand(command, commandType, elapsed);
                opening.fades.push_back(fade);
                advance(fade.durationMs);
                break;
            }
            case 57:   // Wait
                advance(command.integer());
                command.finish();
                break;
            case 60:  // Play a one-shot sound.
            case 61:  // Stop sound.
            case 62:  // Start a priority loop.
            case 63: // Stop priority sound.
                if (linked) opening.audio.push_back(readAudioCommand(command, commandType, elapsed));
                break;
            case 56: { // Dialog
                const auto cue = readDialogueCommand(command);
                if (linked) dialogue.push_back({elapsed, static_cast<uint32_t>(std::max(0, cue.durationMs)),
                                                cue.textId, cue.speaker});
                break;
            }
            case 3:    // UnlockScript
                if (!linked) {
                    opening.nextScript = command.integer();
                    command.finish();
                    opening.handoffMs = elapsed;
                    return;
                }
                break;
            default:
                break;
            }
        }
    };
    opening.startupScript = scripts.inventory.chapterStarts.front();
    readTrack(readTrack, opening.startupScript, 0, false);
    if (!opening.handoffMs || moves.empty()) throw std::runtime_error("The retail intro handoff is missing.");
    readTrack(readTrack, opening.nextScript, 0, true);
    if (elapsed <= opening.handoffMs) throw std::runtime_error("The linked intro shot is missing.");
    opening.durationMs = checkpointName.empty() ? elapsed : checkpointMs;
    // Every text id resolves through the original StringManager (TEXT.md): loadPack and switchPack
    // of the language's pack, then getString, which selects sheet (id >> 12) & 15 and entry
    // id & 0xfff and applies loadPackSheet's text transform.
    RetailStringManager strings(assets);
    strings.loadPack(retailLanguagePack(language));
    if (!strings.switchPack(retailLanguagePack(language)))
        throw std::runtime_error(std::string("Missing retail string pack ") + retailLanguageName(language));
    // The string of a text id that must be on the given sheet (4 ch2, 6 ch3, 3 global), or nullptr.
    const auto sheetString = [&](uint32_t id, uint32_t sheet) -> const char* {
        return (id >> 12 & 0xf) == sheet ? strings.getString(static_cast<int32_t>(id)) : nullptr;
    };
    const auto missionTitle = [&](uint32_t id) {
        const auto catalog = loadCityMissions(assets);
        const auto& mission = catalog.at(id);
        const auto titleId = static_cast<uint32_t>(mission.field28);
        const auto completionId = static_cast<uint32_t>(mission.completionTextId);
        const char* title = sheetString(titleId, 4);
        if (!title) title = sheetString(titleId, 6);
        const char* completion = sheetString(completionId, 4);
        if (!completion) completion = sheetString(completionId, 6);
        if (mission.field0 < 0 || !title) throw std::runtime_error("Invalid retail mission title.");
        return CityMissionTitle{id, mission.sprite,
            static_cast<uint32_t>(mission.field0), title, mission.cashReward, completion ? completion : ""};
    };
    if (openingMissionId) opening.missionTitle = missionTitle(*openingMissionId);
    const auto resolveDialogue = [&](const std::vector<DialogueCommand>& commands) {
        std::vector<CityDialogue> resolved;
        resolved.reserve(commands.size());
        for (const auto& [startMs, durationMs, textId, portrait] : commands) {
            constexpr uint32_t chapterTwoSheet = 4;
            if ((textId >> 12 & 0xf) != chapterTwoSheet) continue;
            const char* text = sheetString(textId, chapterTwoSheet);
            if (!text) throw std::runtime_error("Invalid retail dialogue text ID " + std::to_string(textId));
            resolved.push_back({startMs, durationMs, {}, text, portrait});
        }
        return resolved;
    };
    opening.dialogue = resolveDialogue(dialogue);

    struct PlacementObject {
        uint32_t type;
        std::string model;
        std::array<float, 3> position;
        std::array<float, 3> rotation;
        std::array<float, 3> scale;
        float radius;
        std::optional<uint32_t> radioStation;
        const CityVehicleDefinition* vehicle = nullptr;
        std::vector<std::array<float, 3>> waypoints;
        std::optional<int32_t> npcHealth;
        std::optional<int32_t> npcFaction; // OG-181: NPC +424 (record offset 88)
        std::optional<int32_t> npcWeaponType;
        std::optional<CityNpcRecord> npcRecord; // OG-415: type 5, NPC::Load's words
        uint32_t flags4 = 0;                    // LevelObject +4 (objectFields[0])
        std::array<uint16_t, 2> transformationTriangle{}; // types 6 / 10 / 13: Transformation::Load
    };
    const auto findObject = [&](const std::string& name) -> PlacementObject {
        for (const auto& district : city.districts) {
            CityDataReader map(district.objectsPath, district.objects);
            const auto count = map.integer();
            size_t vehicleIndex = 0;
            for (uint32_t j = 0; j < count; ++j) {
                auto record = map.record();
                const auto type = record.integer();
                if (type == 3) {
                    const auto& vehicle = district.vehicles.at(vehicleIndex++);
                    if (vehicle.name == name)
                        return PlacementObject{3, vehicle.model, vehicle.position, vehicle.rotation, vehicle.scale,
                                               0.f, vehicle.radioStation, &vehicle};
                    continue;
                }
                if (type != 5 && type != 6 && type != 10 && type != 13 && type != 14) continue;
                if (record.string() != name) continue;
                PlacementObject object{};
                object.type = type;
                object.flags4 = record.integer(); // objectFields[0]: LevelObject::Load's +4 flags (OG-415)
                record.skip(12);
                object.model = record.string();
                record.string();  // nodeName
                record.skip(4);   // poolSize
                for (auto& coordinate : object.position) coordinate = record.signedInteger();
                for (auto& angle : object.rotation) angle = record.signedInteger();
                for (auto& factor : object.scale) factor = record.signedInteger() * 0.01f;
                if (type == 6 || type == 10 || type == 13) {
                    // Structs::Marker +72 / +76 (Transformation::Load's materialID / triangleID).
                    const auto unknown72 = record.signedInteger();
                    const auto unknown76 = record.signedInteger();
                    object.transformationTriangle = cityTransformationTriangle(unknown72, unknown76);
                }
                if (type == 6 || type == 13) {
                    record.skip(8);   // The two checkpoint IDs after the Marker fields.
                    object.radius = record.signedInteger();
                    record.skip(1);
                    record.finish();
                }
                if (type == 5) {
                    // NPC::Load copies the seventh NPC field into current and maximum health.
                    // OG-181: the fifth (record offset 88, unknown72[4]) is the NPC +424 faction word.
                    // OG-415: all eleven words (NPC::Load 0x2fe6c1, unknown72[0..10]).
                    CityNpcRecord npc{object.flags4};
                    for (auto& field : npc.fields) field = record.signedInteger();
                    object.npcFaction = npc.fields[4];
                    object.npcHealth = npc.fields[6];
                    object.npcWeaponType = npc.fields[10];
                    object.npcRecord = npc;
                }
                if (type == 14) {
                    // Path::Load consumes a scalar count followed by signed XYZ triples.
                    const auto scalarCount = record.integer();
                    if (scalarCount < 3 || scalarCount % 3 || scalarCount != record.remaining() / 4)
                        throw std::runtime_error("Invalid retail path " + name);
                    object.waypoints.resize(scalarCount / 3);
                    for (auto& point : object.waypoints)
                        for (auto& coordinate : point) coordinate = record.signedInteger();
                    record.finish();
                }
                return object;
            }
        }
        throw std::runtime_error("Missing retail intro object " + name);
    };
    if (!checkpointName.empty()) {
        const auto makeCheckpoint = [&](const std::string& name) {
            const auto marker = findObject(name);
            if ((marker.type != 6 && marker.type != 13) || marker.model.empty() || marker.radius <= 0)
                throw std::runtime_error("Invalid retail checkpoint " + name);
            CityCheckpoint checkpoint{name, loadScene(assets, marker.model),
                                      marker.position, marker.rotation, marker.scale, marker.radius, {}, {}};
            const auto modelName = std::filesystem::u8path(marker.model).filename();
            if (modelName == "checkpoint_arrow.bdae" || modelName == "checkpoint_mission.bdae" ||
                modelName == "checkpoint_drive.bdae" || modelName == "checkpoint_walk.bdae" ||
                modelName == "checkpoint_race.bdae")
                // OG-389: one decode per checkpoint model for the whole load (each name is decoded on
                // its first checkpoint, then shared), not one per checkpoint.
                checkpoint.animation =
                    readClip(*libraries.require(marker.model), &checkpoint.model, "AUTO_SceneAnims_Range");
            return checkpoint;
        };
        if (tutorials.size() < 2) throw std::runtime_error("Missing retail movement tutorials.");
        const auto label = [&](uint32_t id) {
            constexpr uint32_t globalSheet = 3;
            const char* text = sheetString(id, globalSheet);
            return text ? std::string(text) : std::string{};
        };
        const auto& walking = tutorials.front();
        const auto& entering = tutorials[1];
        opening.checkpoint = makeCheckpoint(checkpointName);
        opening.checkpoint->tutorial = {walking.startMs, 0, label(walking.title),
                                        "Use WASD or the arrow keys to walk to the marker."};
        opening.checkpoint->nextTutorial = {entering.startMs - checkpointMs, 0, label(entering.title),
                                             "Approach the Lincoln and press E to enter or exit."};
        if (!payphoneName.empty()) {
            if (tutorials.size() != 4 || departureRadius <= 0 || departureMs < vehicleMs || !payphoneObjectiveId)
                throw std::runtime_error("Invalid retail payphone route.");
            const auto departure = findObject(departureName);
            auto destination = makeCheckpoint(payphoneName);
            const auto& driving = tutorials[2];
            destination.tutorial = {driving.startMs - vehicleMs, 0, label(driving.title),
                                    "Use W/S to accelerate or brake. Use A/D to steer."};
            const char* payphoneObjective = sheetString(*payphoneObjectiveId, 4);
            if (!payphoneObjective)
                throw std::runtime_error("Invalid retail payphone objective text ID.");
            const auto& miniMap = tutorials[3];
            if (miniMap.startMs != departureMs)
                throw std::runtime_error("Invalid retail mini-map tutorial timing.");
            destination.nextTutorial = {0, 0, label(miniMap.title), payphoneObjective};
            opening.payphone = std::move(*std::unique_ptr<CityPayphoneRoute>(new CityPayphoneRoute{
                std::move(destination), departure.position, departureRadius, departureMs - vehicleMs,
                clearConditionsOnDeparture, {}, std::move(payphoneFades), resolveDialogue(payphoneDialogue),
                std::move(payphoneAudio), payphoneCinematicMs, {}, {}, {}, payphoneGameplayFadeMs}));
            if (!fightObjectiveId || !fightTutorial)
                throw std::runtime_error("Missing retail payphone fight text.");
            const char* fightObjective = sheetString(*fightObjectiveId, 4);
            if (!fightObjective)
                throw std::runtime_error("Invalid retail payphone fight objective text ID.");
            opening.payphone->gameplayObjective = fightObjective;
            if (!payphoneCinematicStartMs || !payphoneCinematicEndMs)
                throw std::runtime_error("Missing retail payphone CinematicStart / CinematicEnd.");
            opening.payphone->cinematicStartMs = *payphoneCinematicStartMs; // OG-505
            opening.payphone->cinematicEndMs = *payphoneCinematicEndMs;
            opening.payphone->gameplayTutorial = {0, 0, label(fightTutorial->title), label(fightTutorial->text)};
            opening.payphone->blinkCommandPayload = std::move(fightBlinkPayload);
            opening.payphone->lockCommandPayload = std::move(fightLockPayload);
            opening.payphone->attackCommandPayload = std::move(fightAttackPayload);
            opening.payphone->npcWeapons = std::move(payphoneNpcWeapons);
            opening.payphone->killedCommandPayload = std::move(fightKilledPayload);
            opening.payphone->disableCommandPayload = std::move(fightDisablePayload);
            postFight.dialogue = resolveDialogue(postFightDialogue);
            if (postFight.unlockedScript) {
                auto next = scripts.script(*postFight.unlockedScript);
                const auto nextLength = next.integer();
                if (nextLength < 4) throw std::runtime_error("Incomplete retail next mission script.");
                auto command = next.record();
                if (command.integer() != 64) throw std::runtime_error("Missing retail next mission checkpoint.");
                auto payload = command.remainingBytes();
                const auto checkpoint = readCheckpointCommand(command, 64);
                auto fade = next.record();
                auto start = next.record();
                if (fade.integer() != 42 || start.integer() != 65)
                    throw std::runtime_error("Missing retail next mission title transition.");
                const auto fadeMs = readFadeCommand(fade, 42, 0).durationMs;
                const auto title = missionTitle(start.integer());
                start.finish();
                postFight.nextCheckpoint = std::move(*std::unique_ptr<CityPostFightScene::MissionCheckpoint>(
                    new CityPostFightScene::MissionCheckpoint{makeCheckpoint(checkpoint.object), std::move(payload),
                                                              fadeMs, title}));
                previousCinematicShot.clear();
                auto& cinematic = postFight.nextCheckpoint->cinematic;
                readCinematic(readCinematic, next, nextLength - 3, 0, cinematic, nextMissionMoves,
                              nextMissionDialogue, nextMissionPlacements, &nextMissionAnimations, nullptr, nullptr, 66);
                cinematic.dialogue = resolveDialogue(nextMissionDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4) || next.remaining() < 8)
                    throw std::runtime_error("Invalid retail next mission vehicle objective.");
                auto stolen = next.record();
                if (stolen.integer() != 89) throw std::runtime_error("Missing retail next mission WaitStolen.");
                postFight.nextCheckpoint->vehicleEntryWait = stolen.remainingBytes();
                postFight.nextCheckpoint->targetVehicle = readScriptObject(stolen);
                postFight.nextCheckpoint->vehicleObjective = sheetString(*nextMissionObjectiveId, 4);
                auto delay = next.record();
                auto tutorial = next.record();
                auto protect = next.record();
                auto drive = next.record();
                if (delay.integer() != 57 || tutorial.integer() != 112 || protect.integer() != 70 ||
                    drive.integer() != 105)
                    throw std::runtime_error("Missing retail Hummer checkpoint sequence.");
                postFight.nextCheckpoint->vehicleRouteDelay = delay.remainingBytes();
                delay.signedInteger();
                delay.finish();
                postFight.nextCheckpoint->vehicleTutorialCommand = tutorial.remainingBytes();
                const auto radioTutorial = readScriptTutorial(tutorial);
                postFight.nextCheckpoint->vehicleTutorial = {0, 0, label(radioTutorial.title),
                    "Press [ or ] or use the D-pad to change radio stations. Press E or A to continue."};
                postFight.nextCheckpoint->vehicleProtectionCommand = protect.remainingBytes();
                const auto protection = readMissionCondition(protect, 70);
                if (!protection || protection->target != postFight.nextCheckpoint->targetVehicle)
                    throw std::runtime_error("Retail Hummer protection names a different vehicle.");
                postFight.nextCheckpoint->vehicleCheckpointWait = drive.remainingBytes();
                const auto destination = readCheckpointCommand(drive, 105);
                if (destination.vehicle != postFight.nextCheckpoint->targetVehicle)
                    throw std::runtime_error("Retail Hummer checkpoint names a different vehicle.");
                postFight.nextCheckpoint->vehicleCheckpoint = makeCheckpoint(destination.object);
                auto hide = next.record();
                auto exit = next.record();
                if (hide.integer() != 48 || exit.integer() != 99 ||
                    readScriptObject(exit) != postFight.nextCheckpoint->targetVehicle)
                    throw std::runtime_error("Invalid retail Hummer checkpoint exit.");
                hide.finish();
                previousCinematicShot.clear();
                auto& pier = postFight.nextCheckpoint->pierCinematic;
                readCinematic(readCinematic, next, nextLength, 0, pier, pierMoves,
                              pierDialogue, pierPlacements, &pierAnimations, &pierMotions, nullptr, 66);
                pier.dialogue = resolveDialogue(pierDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail weapon shop objective.");
                auto& route = *postFight.nextCheckpoint;
                route.weaponShopObjective = sheetString(*nextMissionObjectiveId, 4);
                auto driveToShop = next.record();
                if (driveToShop.integer() != 105)
                    throw std::runtime_error("Missing retail weapon shop drive checkpoint.");
                route.weaponShopDriveWait = driveToShop.remainingBytes();
                const auto shopDestination = readCheckpointCommand(driveToShop, 105);
                if (shopDestination.vehicle != route.targetVehicle)
                    throw std::runtime_error("Retail weapon shop route names a different vehicle.");
                route.weaponShopDriveCheckpoint = makeCheckpoint(shopDestination.object);
                auto shopExit = next.record();
                if (shopExit.integer() != 99 || readScriptObject(shopExit) != route.targetVehicle)
                    throw std::runtime_error("Invalid retail weapon shop exit.");
                previousCinematicShot.clear();
                readCinematic(readCinematic, next, nextLength, 0, route.weaponShopCinematic,
                              shopMoves, shopDialogue, shopPlacements, nullptr, &shopMotions, nullptr, 76);
                route.weaponShopCinematic.dialogue = resolveDialogue(shopDialogue);
                auto approach = next.record();
                auto shopTutorial = next.record();
                if (approach.integer() != 64 || shopTutorial.integer() != 47)
                    throw std::runtime_error("Missing retail weapon shop approach sequence.");
                route.weaponShopEntrance = std::move(weaponShopEntrance);
                route.weaponShopEntranceMarker = makeCheckpoint(route.weaponShopEntrance);
                route.weaponShopApproachWait = approach.remainingBytes();
                route.weaponShopApproach = makeCheckpoint(readCheckpointCommand(approach, 64).object);
                route.weaponShopTutorialCommand = shopTutorial.remainingBytes();
                const auto shopHelp = readScriptTutorial(shopTutorial);
                route.weaponShopTutorial = {0, 0, label(shopHelp.title), label(shopHelp.text)};
                auto unlockShop = next.record();
                auto blink = next.record();
                auto enterShop = next.record();
                if (unlockShop.integer() != 77 || blink.integer() != 111 || enterShop.integer() != 64)
                    throw std::runtime_error("Missing retail weapon shop unlock and entrance gate.");
                route.weaponShopUnlock = unlockShop.remainingBytes();
                route.weaponShopHudBlink = blink.remainingBytes();
                route.weaponShopEntranceWait = enterShop.remainingBytes();
                if (readScriptObject(unlockShop) != route.weaponShopEntrance ||
                    readCheckpointCommand(enterShop, 64).object != route.weaponShopEntrance)
                    throw std::runtime_error("Retail weapon shop entrance commands name different shops.");
                auto hideShop = next.record();
                if (hideShop.integer() != 48) throw std::runtime_error("Missing retail shop tutorial dismissal.");
                hideShop.finish();
                const auto readReturnObjective = [&] {
                    auto command = next.record();
                    if (command.integer() != 66) throw std::runtime_error("Missing retail LC return objective.");
                    const auto id = readMissionObjective(command);
                    if (!sheetString(id, 4))
                        throw std::runtime_error("Invalid retail LC return objective.");
                    return sheetString(id, 4);
                };
                route.returnToHummerObjective = readReturnObjective();
                auto returnToHummer = next.record();
                if (returnToHummer.integer() != 89)
                    throw std::runtime_error("Missing retail return to Hummer gate.");
                route.returnToHummerWait = returnToHummer.remainingBytes();
                if (readScriptObject(returnToHummer) != route.targetVehicle)
                    throw std::runtime_error("Retail return gate names a different vehicle.");
                route.returnToLcObjective = readReturnObjective();
                auto returnToLc = next.record();
                if (returnToLc.integer() != 105)
                    throw std::runtime_error("Missing retail drive to LC gate.");
                route.returnToLcWait = returnToLc.remainingBytes();
                const auto lcDestination = readCheckpointCommand(returnToLc, 105);
                if (lcDestination.vehicle != route.targetVehicle)
                    throw std::runtime_error("Retail LC checkpoint names a different vehicle.");
                route.returnToLcCheckpoint = makeCheckpoint(lcDestination.object);
                auto arrivalFade = next.record();
                auto wait = next.record();
                auto exitLc = next.record();
                auto clearConditions = next.record();
                auto startScene = next.record();
                if (arrivalFade.integer() != 42 || wait.integer() != 57 || exitLc.integer() != 99 ||
                    clearConditions.integer() != 68 || startScene.integer() != 15 ||
                    readScriptObject(exitLc) != route.targetVehicle)
                    throw std::runtime_error("Invalid retail LC arrival sequence.");
                route.returnToLcFadeMs = readFadeCommand(arrivalFade, 42, 0).durationMs;
                if (!route.returnToLcFadeMs) throw std::runtime_error("Missing retail LC arrival fade duration.");
                route.returnToLcWaitMs = wait.integer();
                wait.finish();
                clearConditions.finish();
                startScene.finish();
                previousCinematicShot.clear();
                auto& closing = route.lcClosingCinematic;
                closing.cinematicStart = CityMissionCinematic::CinematicCommand{}; // OG-505: the 15 just before the scene's first command
                closing.fades.push_back({0, 0, false});
                readCinematic(readCinematic, next, nextLength, 0, closing, lcClosingMoves,
                              lcClosingDialogue, lcClosingPlacements, &lcClosingAnimations,
                              &lcClosingMotions, nullptr, 67);
                closing.dialogue = resolveDialogue(lcClosingDialogue);
                auto unlockNext = next.record();
                if (unlockNext.integer() != 3) throw std::runtime_error("Missing retail LC mission handoff.");
                route.lcUnlockedScript = unlockNext.integer();
                unlockNext.finish();
                auto postLc = scripts.script(*route.lcUnlockedScript);
                const auto postLcLength = postLc.integer();
                if (postLcLength < 3) throw std::runtime_error("Incomplete retail post-LC mission script.");
                auto gate = postLc.record();
                auto postLcFade = postLc.record();
                auto postLcStart = postLc.record();
                if (gate.integer() != 64 || postLcFade.integer() != 42 || postLcStart.integer() != 65)
                    throw std::runtime_error("Invalid retail post-LC mission entrance.");
                route.postLcCheckpointWait = gate.remainingBytes();
                if (readCheckpointCommand(gate, 64).object != route.marker.name)
                    throw std::runtime_error("Retail post-LC mission entrance changed location.");
                route.postLcFadeMs = readFadeCommand(postLcFade, 42, 0).durationMs;
                route.postLcTitle = missionTitle(postLcStart.integer());
                postLcStart.finish();
                previousCinematicShot.clear();
                route.postLcIntro.fades.push_back({0, 0, false});
                readCinematic(readCinematic, postLc, postLcLength - 3, 0, route.postLcIntro, postLcMoves,
                              postLcDialogue, postLcPlacements, &postLcAnimations, &postLcMotions, nullptr, 66);
                route.postLcIntro.dialogue = resolveDialogue(postLcDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail post-LC drive objective.");
                route.postLcDriveObjective = sheetString(*nextMissionObjectiveId, 4);
                auto vehicleWait = postLc.record();
                auto protectVehicle = postLc.record();
                auto driveWait = postLc.record();
                if (vehicleWait.integer() != 89 || protectVehicle.integer() != 70 || driveWait.integer() != 105)
                    throw std::runtime_error("Invalid retail post-LC drive sequence.");
                route.postLcVehicleWait = vehicleWait.remainingBytes();
                route.postLcVehicleProtection = protectVehicle.remainingBytes();
                route.postLcDriveWait = driveWait.remainingBytes();
                const auto postLcProtection = readMissionCondition(protectVehicle, 70);
                const auto postLcDestination = readCheckpointCommand(driveWait, 105);
                if (readScriptObject(vehicleWait) != route.targetVehicle || !postLcProtection ||
                    postLcProtection->target != route.targetVehicle || postLcDestination.vehicle != route.targetVehicle)
                    throw std::runtime_error("Retail post-LC drive names a different vehicle.");
                route.postLcDriveCheckpoint = makeCheckpoint(postLcDestination.object);
                auto exitPostLc = postLc.record();
                if (exitPostLc.integer() != 99 || readScriptObject(exitPostLc) != route.targetVehicle)
                    throw std::runtime_error("Invalid retail post-LC vehicle exit.");
                auto postLcArrivalFade = postLc.record();
                if (postLcArrivalFade.integer() != 42)
                    throw std::runtime_error("Missing retail Loco scene fade.");
                route.postLcArrivalFadeMs = readFadeCommand(postLcArrivalFade, 42, 0).durationMs;
                if (!route.postLcArrivalFadeMs) throw std::runtime_error("Invalid retail Loco scene fade duration.");
                previousCinematicShot.clear();
                route.postLcAmbush.fades.push_back({0, 0, false});
                readCinematic(readCinematic, postLc, postLcLength, 0, route.postLcAmbush, postLcAmbushMoves,
                              postLcAmbushDialogue, postLcAmbushPlacements, &postLcAmbushAnimations, &postLcAmbushMotions, nullptr, 66, &postLcAmbushDrives);
                const auto resolveDrives = [&](CityMissionCinematic& scene, const auto& commands) {
                    for (const auto& drive : commands) {
                        const auto marker = findObject(drive.marker);
                        if (marker.type != 10 || !findObject(drive.actor).vehicle || !drive.speedKmh)
                            throw std::runtime_error("Invalid retail cinematic vehicle destination.");
                        // Convert the retail km/h argument to centimetres per millisecond.
                        scene.vehicleDrives.push_back({drive.time, drive.actor, marker.position, drive.speedKmh / 36.f,
                                                       marker.rotation});
                    }
                };
                resolveDrives(route.postLcAmbush, postLcAmbushDrives);
                route.postLcAmbush.dialogue = resolveDialogue(postLcAmbushDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail Loco objective.");
                route.postLcAmbushObjective = sheetString(*nextMissionObjectiveId, 4);
                for (const auto expected : {100u, 69u, 69u}) {
                    auto condition = postLc.record();
                    if (condition.integer() != expected)
                        throw std::runtime_error("Missing retail Loco tailing condition.");
                    route.postLcTailConditions.emplace_back(expected, condition.remainingBytes());
                    readMissionCondition(condition, expected);
                }
                std::vector<NamedMove> tailCameras;
                std::vector<DialogueCommand> tailDialogue;
                std::vector<std::pair<uint32_t, CityScriptActorPlacement>> tailPlacements;
                readCinematic(readCinematic, postLc, postLcLength, 0, route.postLcTail, tailCameras,
                              tailDialogue, tailPlacements, nullptr, &postLcTailMotions, nullptr, 68);
                if (!tailCameras.empty() || !tailDialogue.empty() || !tailPlacements.empty())
                    throw std::runtime_error("Unexpected retail Loco tailing presentation command.");
                // OG-409: script 25 102's GSBlockingTutorial caption (MenuManager tutorial ids, sheet 3).
                for (auto& tutorial : route.postLcTail.blockingTutorials)
                    tutorial.caption = {0, 0, label(tutorial.title), label(tutorial.text)};
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                route.postLcConfrontation.fades.push_back({0, 0, false});
                readCinematic(readCinematic, postLc, postLcLength, 0, route.postLcConfrontation,
                              postLcConfrontationMoves, postLcConfrontationDialogue, postLcConfrontationPlacements,
                              &postLcConfrontationAnimations, &postLcConfrontationMotions, nullptr, 66);
                route.postLcConfrontation.dialogue = resolveDialogue(postLcConfrontationDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail post-tailing objective.");
                route.postLcConfrontationObjective = sheetString(*nextMissionObjectiveId, 4);
                const auto readWalkCheckpoint = [&](size_t i) {
                    auto wait = postLc.record();
                    if (wait.integer() != 64) throw std::runtime_error("Missing retail post-confrontation checkpoint.");
                    route.postLcWalkWaits[i] = wait.remainingBytes();
                    route.postLcWalkCheckpoints[i] = makeCheckpoint(readCheckpointCommand(wait, 64).object);
                };
                readWalkCheckpoint(0);
                readWalkCheckpoint(1);
                previousCinematicShot.clear();
                readCinematic(readCinematic, postLc, postLcLength, 0, route.postLcPhone, postLcPhoneMoves,
                              postLcPhoneDialogue, postLcPhonePlacements, &postLcPhoneAnimations, nullptr, nullptr, 81);
                route.postLcPhone.dialogue = resolveDialogue(postLcPhoneDialogue);
                auto phoneReveal = postLc.record();
                if (phoneReveal.integer() != 41) throw std::runtime_error("Missing retail phone scene reveal.");
                const auto reveal = readFadeCommand(phoneReveal, 41, route.postLcPhone.durationMs);
                if (!route.postLcPhone.followCameraMs) route.postLcPhone.followCameraMs = reveal.startMs;
                route.postLcPhone.fades.push_back(reveal);
                route.postLcPhone.durationMs += reveal.durationMs;
                readWalkCheckpoint(2);
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                readCinematic(readCinematic, postLc, postLcLength, 0, route.postLcFightIntro, postLcFightIntroMoves,
                              postLcFightIntroDialogue, postLcFightIntroPlacements, &postLcFightIntroAnimations,
                              nullptr, nullptr, 66);
                route.postLcFightIntro.dialogue = resolveDialogue(postLcFightIntroDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail Loco fight objective.");
                route.postLcFightObjective = sheetString(*nextMissionObjectiveId, 4);
                for (const auto expectedActor : {"Loco_00", "Loco_01"}) {
                    auto weapon = postLc.record();
                    if (weapon.integer() != 82 || weapon.string() != expectedActor || weapon.integer() != 0)
                        throw std::runtime_error("Invalid retail Loco fight weapon cue.");
                    weapon.finish();
                    route.postLcFightWeapons.insert_or_assign(expectedActor, 0);
                }
                for (const auto expected : {29u, 29u, 101u, 23u, 101u, 23u, 99u, 67u}) {
                    auto cue = postLc.record();
                    if (cue.integer() != expected) throw std::runtime_error("Missing retail Loco fight command.");
                    auto payload = cue.remainingBytes();
                    if (expected == 29) readActorAttack(cue);
                    else if (expected == 101) decodeCityWaitEscape({expected, payload});
                    else if (expected == 67) cue.finish();
                    else readScriptObject(cue);
                    route.postLcFightCommands.emplace_back(expected, std::move(payload));
                }
                auto unlockLocoNext = postLc.record();
                if (unlockLocoNext.integer() != 3) throw std::runtime_error("Missing retail Loco mission handoff.");
                route.locoUnlockedScript = unlockLocoNext.integer();
                unlockLocoNext.finish();
                auto locoNext = scripts.script(*route.locoUnlockedScript);
                const auto locoNextLength = locoNext.integer();
                auto locoGate = locoNext.record();
                auto locoFade = locoNext.record();
                auto locoStart = locoNext.record();
                if (locoNextLength < 3 || locoGate.integer() != 64 || locoFade.integer() != 42 ||
                    locoStart.integer() != 65)
                    throw std::runtime_error("Invalid retail mission entrance after Loco.");
                route.locoNextCheckpointWait = locoGate.remainingBytes();
                if (readCheckpointCommand(locoGate, 64).object != route.marker.name)
                    throw std::runtime_error("Retail mission entrance after Loco changed location.");
                route.locoNextFadeMs = readFadeCommand(locoFade, 42, 0).durationMs;
                route.locoNextTitle = missionTitle(locoStart.integer());
                locoStart.finish();
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                route.locoNextIntro.fades.push_back({0, 0, false});
                readCinematic(readCinematic, locoNext, locoNextLength - 3, 0, route.locoNextIntro, locoNextMoves,
                              locoNextDialogue, locoNextPlacements, &locoNextAnimations, nullptr, nullptr, 66);
                route.locoNextIntro.dialogue = resolveDialogue(locoNextDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail mission objective after Loco.");
                route.locoNextObjective = sheetString(*nextMissionObjectiveId, 4);
                auto guardEnable = locoNext.record();
                if (guardEnable.integer() != 21) throw std::runtime_error("Missing retail Loco guard placement.");
                const auto guard = readActorPlacement(guardEnable, 21);
                const auto guardMarker = findObject(guard.marker);
                if (guardMarker.type != 10) throw std::runtime_error("Invalid retail Loco guard marker.");
                route.locoGuardPlacement = CityCinematicPlacement{0, guard.actor, guardMarker.position,
                                                                  guardMarker.rotation, true};
                for (const auto expected : {87u, 57u, 99u}) {
                    auto command = locoNext.record();
                    if (command.integer() != expected) throw std::runtime_error("Missing retail Loco guard gate.");
                    auto payload = command.remainingBytes();
                    if ((expected == 87 && decodeCityWaitKilled({expected, payload}) != guard.actor) ||
                        (expected == 99 && decodeCityStopObject({expected, payload}) != "Player"))
                        throw std::runtime_error("Invalid retail Loco guard gate.");
                    if (expected == 57) {
                        command.integer();
                        command.finish();
                    }
                    route.locoGuardCommands.emplace_back(expected, std::move(payload));
                }
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                readCinematic(readCinematic, locoNext, locoNextLength, 0, route.locoCooperIntro, locoCooperMoves,
                              locoCooperDialogue, locoCooperPlacements, nullptr, nullptr, nullptr, 66, &locoCooperDrives);
                if (locoCooperDrives.size() != 1)
                    throw std::runtime_error("Missing retail Cooper drive.");
                resolveDrives(route.locoCooperIntro, locoCooperDrives);
                route.locoCooperIntro.dialogue = resolveDialogue(locoCooperDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail objective after the Cooper cinematic.");
                route.locoCooperObjective = sheetString(*nextMissionObjectiveId, 4);
                auto enableDriver = locoNext.record();
                if (enableDriver.integer() != 21) throw std::runtime_error("Missing retail Cooper driver.");
                const auto driver = readActorPlacement(enableDriver, 21);
                const auto driverMarker = findObject(driver.marker);
                auto enterCooper = locoNext.record();
                if (driverMarker.type != 10 || enterCooper.integer() != 37 ||
                    enterCooper.string() != driver.actor || enterCooper.string() != locoCooperDrives.front().actor)
                    throw std::runtime_error("Invalid retail Cooper entry.");
                enterCooper.finish();
                route.cooperDriverPlacement = CityCinematicPlacement{0, driver.actor, driverMarker.position,
                                                                   driverMarker.rotation, true};
                for (const auto expected : {101u, 23u, 23u, 23u, 67u}) {
                    auto command = locoNext.record();
                    if (command.integer() != expected) throw std::runtime_error("Missing retail Cooper escape command.");
                    auto payload = command.remainingBytes();
                    if (expected == 101 && decodeCityWaitEscape({expected, payload}).target != driver.actor)
                        throw std::runtime_error("Invalid retail Cooper escape target.");
                    if (expected == 23) readScriptObject(command);
                    if (expected == 67) command.finish();
                    route.cooperEscapeCommands.emplace_back(expected, std::move(payload));
                }
                auto unlock = locoNext.record();
                if (unlock.integer() != 3) throw std::runtime_error("Missing retail Cooper mission handoff.");
                route.cooperUnlockedScript = unlock.integer();
                unlock.finish();
                auto cooperNext = scripts.script(*route.cooperUnlockedScript);
                const auto cooperNextLength = cooperNext.integer();
                auto cooperGate = cooperNext.record();
                auto cooperFade = cooperNext.record();
                auto cooperStart = cooperNext.record();
                if (cooperNextLength < 3 || cooperGate.integer() != 64 || cooperFade.integer() != 42 ||
                    cooperStart.integer() != 65)
                    throw std::runtime_error("Invalid retail mission entrance after the Cooper escape.");
                route.cooperNextCheckpointWait = cooperGate.remainingBytes();
                if (readCheckpointCommand(cooperGate, 64).object != route.marker.name)
                    throw std::runtime_error("Retail mission entrance after the Cooper escape changed location.");
                route.cooperNextFadeMs = readFadeCommand(cooperFade, 42, 0).durationMs;
                route.cooperNextTitle = missionTitle(cooperStart.integer());
                cooperStart.finish();
                previousCinematicShot.clear();
                route.cooperNextIntro.fades.push_back({0, 0, false});
                readCinematic(readCinematic, cooperNext, cooperNextLength - 3, 0, route.cooperNextIntro,
                              cooperNextMoves, cooperNextDialogue, cooperNextPlacements, &cooperNextAnimations,
                              nullptr, nullptr, 89, nullptr, &route);
                // WaitStolen's named payload is read by the live mission after the opening.
                route.cooperNextIntro.dialogue = resolveDialogue(cooperNextDialogue);
                auto driveObjective = cooperNext.record();
                if (driveObjective.integer() != 66) throw std::runtime_error("Missing retail script 27 drive objective.");
                const auto objectiveId = readMissionObjective(driveObjective);
                if (!sheetString(objectiveId, 4))
                    throw std::runtime_error("Invalid retail script 27 drive objective.");
                route.cooperNextDriveObjective = sheetString(objectiveId, 4);
                auto driveCheckpoint = cooperNext.record();
                if (driveCheckpoint.integer() != 105) throw std::runtime_error("Missing retail script 27 drive checkpoint.");
                auto drivePayload = driveCheckpoint.remainingBytes();
                const auto driveTarget = readCheckpointCommand(driveCheckpoint, 105);
                if (driveTarget.vehicle != route.targetVehicle)
                    throw std::runtime_error("Retail script 27 requires a different drive vehicle.");
                route.cooperNextDriveCheckpoint = makeCheckpoint(driveTarget.object);
                route.cooperNextDriveCommands.emplace_back(105, std::move(drivePayload));
                auto exitHummer = cooperNext.record();
                auto cooperArrivalFade = cooperNext.record();
                if (exitHummer.integer() != 99 || readScriptObject(exitHummer) != route.targetVehicle ||
                    cooperArrivalFade.integer() != 42)
                    throw std::runtime_error("Missing retail C2M501 arrival transition.");
                route.cooperNextArrivalFadeMs = readFadeCommand(cooperArrivalFade, 42, 0).durationMs;
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                route.cooperNextArrival.fades.push_back({0, 0, false});
                readCinematic(readCinematic, cooperNext, cooperNextLength, 0, route.cooperNextArrival,
                              cooperArrivalMoves, cooperArrivalDialogue, cooperArrivalPlacements, &cooperArrivalAnimations,
                              &cooperArrivalMotions, nullptr, 66, nullptr, nullptr, true);
                route.cooperNextArrival.dialogue = resolveDialogue(cooperArrivalDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail C2M501 fight objective.");
                route.cooperNextFightObjective = sheetString(*nextMissionObjectiveId, 4);
                for (const auto expected : {46u, 85u, 85u, 85u, 91u, 23u, 23u, 23u, 57u}) {
                    auto command = cooperNext.record();
                    if (command.integer() != expected) throw std::runtime_error("Missing retail C2M501 fight command.");
                    auto payload = command.remainingBytes();
                    if (expected == 85) route.cooperFightTargets.push_back(decodeCityKillTarget({expected, payload}));
                    else if (expected == 23) readScriptObject(command);
                    else if (expected == 57) command.integer();
                    if (expected != 85 && expected != 23) command.finish();
                    route.cooperFightCommands.emplace_back(expected, std::move(payload));
                }
                previousCinematicShot.clear();
                readCinematic(readCinematic, cooperNext, cooperNextLength, 0, route.cooperNextClosing,
                              cooperClosingMoves, cooperClosingDialogue, cooperClosingPlacements, &cooperClosingAnimations,
                              nullptr, nullptr, 67);
                route.cooperNextClosing.dialogue = resolveDialogue(cooperClosingDialogue);
                auto unlockBrawlNext = cooperNext.record();
                if (unlockBrawlNext.integer() != 3) throw std::runtime_error("Missing retail C2M501 mission handoff.");
                route.brawlUnlockedScript = unlockBrawlNext.integer();
                unlockBrawlNext.finish();
                auto closingAudio = cooperNext.record();
                if (closingAudio.integer() != 63) throw std::runtime_error("Missing retail C2M501 closing audio cue.");
                route.cooperNextClosing.audio.push_back(readAudioCommand(closingAudio, 63, route.cooperNextClosing.durationMs));

                auto brawlNext = scripts.script(*route.brawlUnlockedScript);
                const auto brawlNextLength = brawlNext.integer();
                auto brawlGate = brawlNext.record();
                auto brawlFade = brawlNext.record();
                auto brawlStart = brawlNext.record();
                if (brawlNextLength < 3 || brawlGate.integer() != 64 || brawlFade.integer() != 42 ||
                    brawlStart.integer() != 65)
                    throw std::runtime_error("Invalid retail mission entrance after C2M501.");
                route.brawlNextCheckpointWait = brawlGate.remainingBytes();
                if (readCheckpointCommand(brawlGate, 64).object != route.marker.name)
                    throw std::runtime_error("Retail mission entrance after C2M501 changed location.");
                route.brawlNextFadeMs = readFadeCommand(brawlFade, 42, 0).durationMs;
                route.brawlNextTitle = missionTitle(brawlStart.integer());
                brawlStart.finish();
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                route.brawlNextIntro.fades.push_back({0, 0, false});
                readCinematic(readCinematic, brawlNext, brawlNextLength - 3, 0, route.brawlNextIntro, brawlNextMoves,
                              brawlNextDialogue, brawlNextPlacements, &brawlNextAnimations, nullptr, nullptr, 66);
                route.brawlNextIntro.dialogue = resolveDialogue(brawlNextDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail script 28 objective.");
                route.brawlNextObjective = sheetString(*nextMissionObjectiveId, 4);
                auto basketballGate = brawlNext.record();
                auto basketballExit = brawlNext.record();
                if (basketballGate.integer() != 64 || basketballExit.integer() != 99 ||
                    readScriptObject(basketballExit) != "Player")
                    throw std::runtime_error("Missing retail basketball checkpoint or exit.");
                route.basketballWait = basketballGate.remainingBytes();
                route.basketballCheckpoint = makeCheckpoint(readCheckpointCommand(basketballGate, 64).object);
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                readCinematic(readCinematic, brawlNext, brawlNextLength, 0, route.basketballArrival,
                              basketballMoves, basketballDialogue, basketballPlacements, nullptr, nullptr, nullptr, 66);
                route.basketballArrival.dialogue = resolveDialogue(basketballDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail basketball fight objective.");
                route.basketballFightObjective = sheetString(*nextMissionObjectiveId, 4);
                for (const auto expected : {57u, 47u, 57u, 46u, 85u, 85u, 85u, 91u}) {
                    auto command = brawlNext.record();
                    if (command.integer() != expected) throw std::runtime_error("Missing retail basketball fight command.");
                    auto payload = command.remainingBytes();
                    if (expected == 85) route.basketballFightTargets.push_back(decodeCityKillTarget({expected, payload}));
                    else if (expected == 47) {
                        const auto tutorial = decodeCityScriptTutorial({expected, payload});
                        route.basketballTutorial = {0, 0, label(tutorial.title), label(tutorial.text)};
                    } else {
                        if (expected == 57) command.integer();
                        command.finish();
                    }
                    route.basketballFightCommands.emplace_back(expected, std::move(payload));
                }
                auto fadeOut = brawlNext.record();
                auto hideTutorial = brawlNext.record();
                if (fadeOut.integer() != 42 || hideTutorial.integer() != 48)
                    throw std::runtime_error("Missing retail basketball closing fade or tutorial hide.");
                hideTutorial.finish();
                auto& basketballClosing = route.basketballClosing;
                const auto firstFade = readFadeCommand(fadeOut, 42, 0);
                basketballClosing.fades.push_back(firstFade);
                basketballClosing.durationMs = firstFade.durationMs;
                route.basketballTutorialHideMs = firstFade.durationMs;
                previousCinematicShot.clear();
                readCinematic(readCinematic, brawlNext, brawlNextLength, 0, basketballClosing,
                              basketballClosingMoves, basketballClosingDialogue, basketballClosingPlacements,
                              nullptr, nullptr, nullptr, 67, nullptr, nullptr, true);
                basketballClosing.dialogue = resolveDialogue(basketballClosingDialogue);
                route.basketballMissionOverMs = basketballClosing.durationMs;
                auto basketballReveal = brawlNext.record();
                auto basketballUnlock = brawlNext.record();
                if (basketballReveal.integer() != 41 || basketballUnlock.integer() != 3)
                    throw std::runtime_error("Missing retail basketball closing reveal or mission handoff.");
                const auto revealFade = readFadeCommand(basketballReveal, 41, basketballClosing.durationMs);
                basketballClosing.fades.push_back(revealFade);
                basketballClosing.durationMs += revealFade.durationMs;
                route.basketballUnlockedScript = basketballUnlock.integer();
                basketballUnlock.finish();

                auto postBasketball = scripts.script(*route.basketballUnlockedScript);
                const auto postBasketballLength = postBasketball.integer();
                auto postBasketballGate = postBasketball.record();
                auto postBasketballFade = postBasketball.record();
                auto postBasketballStart = postBasketball.record();
                if (postBasketballLength < 3 || postBasketballGate.integer() != 64 ||
                    postBasketballFade.integer() != 42 || postBasketballStart.integer() != 65)
                    throw std::runtime_error("Invalid retail mission entrance after the basketball fight.");
                route.postBasketballCheckpointWait = postBasketballGate.remainingBytes();
                if (readCheckpointCommand(postBasketballGate, 64).object != route.marker.name)
                    throw std::runtime_error("Retail mission entrance after the basketball fight changed location.");
                route.postBasketballFadeMs = readFadeCommand(postBasketballFade, 42, 0).durationMs;
                route.postBasketballTitle = missionTitle(postBasketballStart.integer());
                postBasketballStart.finish();
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                route.postBasketballIntro.fades.push_back({0, 0, false});
                readCinematic(readCinematic, postBasketball, postBasketballLength - 3, 0, route.postBasketballIntro,
                              postBasketballMoves, postBasketballDialogue, postBasketballPlacements,
                              &postBasketballAnimations, nullptr, nullptr, 66);
                route.postBasketballIntro.dialogue = resolveDialogue(postBasketballDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail script 29 objective.");
                route.postBasketballObjective = sheetString(*nextMissionObjectiveId, 4);
                auto postBasketballDestination = postBasketball.record();
                if (postBasketballDestination.integer() != 64)
                    throw std::runtime_error("Missing retail script 29 destination.");
                route.postBasketballDestinationWait = postBasketballDestination.remainingBytes();
                route.postBasketballDestination = makeCheckpoint(readCheckpointCommand(postBasketballDestination, 64).object);
                for (const auto expected : {21u, 70u, 21u, 21u, 21u, 21u, 89u}) {
                    auto stage = postBasketball.record();
                    if (stage.integer() != expected)
                        throw std::runtime_error("Invalid retail script 29 vehicle staging.");
                    if (expected == 21) {
                        postBasketballApproach.emplace_back(0, readActorPlacement(stage, expected));
                    } else {
                        auto payload = stage.remainingBytes();
                        if (expected == 89) {
                            route.postBasketballVehicle = readScriptObject(stage);
                        } else {
                            const auto condition = readMissionCondition(stage, expected);
                            if (!condition || condition->target != postBasketballApproach.front().second.actor)
                                throw std::runtime_error("Invalid retail script 29 vehicle protection.");
                        }
                        route.postBasketballVehicleCommands.emplace_back(expected, std::move(payload));
                    }
                }
                if (postBasketballApproach.front().second.actor != route.postBasketballVehicle)
                    throw std::runtime_error("Invalid retail script 29 required vehicle.");

                auto& ambushScene = route.postBasketballAmbush;
                previousCinematicShot.clear();
                readCinematic(readCinematic, postBasketball, postBasketballLength, 0, ambushScene,
                              postBasketballAmbushMoves, postBasketballAmbushDialogue, postBasketballAmbushPlacements,
                              &postBasketballAmbushAnimations, &postBasketballAmbushMotions, nullptr, 16);
                ambushScene.dialogue = resolveDialogue(postBasketballAmbushDialogue);
                auto ambushFollow = postBasketball.record();
                if (ambushFollow.integer() != 13)
                    throw std::runtime_error("Missing retail script 29 follow-camera handoff.");
                const auto follow = readCameraCommand(ambushFollow, 13);
                ambushScene.followCameraMs = ambushScene.durationMs;
                ambushScene.followCameraTransitionMs = static_cast<uint32_t>(std::max(0, follow.transitionMs));
                for (size_t i = 0; i < 5; ++i) {
                    auto tag = postBasketball.record();
                    if (tag.integer() != 85) throw std::runtime_error("Missing retail script 29 ambush target.");
                    route.postBasketballAmbushTargets.push_back(readScriptObject(tag));
                }
                nextMissionObjectiveId.reset();
                readCinematic(readCinematic, postBasketball, postBasketballLength, 0, ambushScene,
                              postBasketballAmbushMoves, postBasketballAmbushDialogue, postBasketballAmbushPlacements,
                              nullptr, nullptr, nullptr, 66);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail script 29 ambush objective.");
                route.postBasketballAmbushObjective = sheetString(*nextMissionObjectiveId, 4);
                for (const auto expected : {29u, 57u, 29u, 29u, 101u, 23u, 101u, 23u, 101u, 23u,
                                            101u, 23u, 101u, 23u, 101u}) {
                    auto escape = postBasketball.record();
                    if (escape.integer() != expected)
                        throw std::runtime_error("Invalid retail script 29 escape command.");
                    auto payload = escape.remainingBytes();
                    if (expected == 29) {
                        if (readActorAttack(escape).target != "Player")
                            throw std::runtime_error("Invalid retail script 29 attack target.");
                    } else if (expected == 101) {
                        const auto wait = decodeCityWaitEscape({expected, payload});
                        if (std::find(route.postBasketballAmbushTargets.begin(), route.postBasketballAmbushTargets.end(),
                                      wait.target) == route.postBasketballAmbushTargets.end()) {
                            if (!route.postBasketballEscapeMarker.empty())
                                throw std::runtime_error("Unexpected second retail script 29 escape marker.");
                            route.postBasketballEscapeMarker = wait.target;
                            route.postBasketballEscapePosition = findObject(wait.target).position;
                        }
                    } else if (expected == 23) {
                        readScriptObject(escape);
                    } else {
                        escape.integer();
                        escape.finish();
                    }
                    route.postBasketballEscapeCommands.emplace_back(expected, std::move(payload));
                }
                auto briefingStart = postBasketball.record();
                auto briefingFade = postBasketball.record();
                auto briefingExit = postBasketball.record();
                if (briefingStart.integer() != 15 || briefingFade.integer() != 42 ||
                    briefingExit.integer() != 99 || readScriptObject(briefingExit) != "Player")
                    throw std::runtime_error("Invalid retail script 29 post-escape briefing.");
                briefingStart.finish();
                route.postBasketballBriefingFadeMs = readFadeCommand(briefingFade, 42, 0).durationMs;
                std::vector<NamedMove> briefingMoves;
                std::vector<std::pair<uint32_t, CityScriptActorPlacement>> briefingPlacements;
                route.postBasketballBriefing.fades.push_back({0, 0, false});
                // OG-505: the 15 comes before the FadeOut the port plays before this scene (postBasketballBriefingFadeMs).
                // OG-540: the entrance (93 15, 94 FadeOut, 95 StopObject(Player)) says so: vulkan.cpp runs the 15 as the
                // scene becomes pending and the FadeOut, the StopObject and the scene's start after its bars span
                // (cityCinematicStartBeforeEntrance); this time-0 CinematicStart then counts as reached.
                route.postBasketballBriefing.cinematicStart = CityMissionCinematic::CinematicCommand{};
                readCinematic(readCinematic, postBasketball, postBasketballLength, 0, route.postBasketballBriefing,
                              briefingMoves, postBasketballBriefingDialogue, briefingPlacements,
                              nullptr, nullptr, nullptr, 16);
                if (!briefingMoves.empty() || !briefingPlacements.empty())
                    throw std::runtime_error("Unexpected camera or actor placement in script 29 briefing.");
                route.postBasketballBriefing.dialogue = resolveDialogue(postBasketballBriefingDialogue);

                auto repairObjective = postBasketball.record();
                auto repairDriveGate = postBasketball.record();
                auto repairArrivalStart = postBasketball.record();
                auto repairArrivalExit = postBasketball.record();
                if (repairObjective.integer() != 66 || repairDriveGate.integer() != 105 ||
                    repairArrivalStart.integer() != 15 || repairArrivalExit.integer() != 99 ||
                    readScriptObject(repairArrivalExit) != "Player")
                    throw std::runtime_error("Invalid retail repair drive or arrival.");
                repairArrivalStart.finish();
                route.repairArrival.cinematicStart = CityMissionCinematic::CinematicCommand{}; // OG-505: the 15 before the scene's StopObject
                const auto repairObjectiveId = readMissionObjective(repairObjective);
                if (!sheetString(repairObjectiveId, 4))
                    throw std::runtime_error("Invalid retail repair drive objective.");
                route.repairDriveObjective = sheetString(repairObjectiveId, 4);
                route.repairDriveWait = repairDriveGate.remainingBytes();
                const auto repairGate = readCheckpointCommand(repairDriveGate, 105);
                if (repairGate.vehicle != route.postBasketballVehicle)
                    throw std::runtime_error("Retail repair route requires a different car.");
                route.repairDriveCheckpoint = makeCheckpoint(repairGate.object);

                previousCinematicShot.clear();
                auto& repairArrival = route.repairArrival;
                readCinematic(readCinematic, postBasketball, postBasketballLength, 0, repairArrival,
                              repairArrivalMoves, repairArrivalDialogue, repairArrivalPlacements,
                              nullptr, nullptr, nullptr, 16);
                repairArrival.dialogue = resolveDialogue(repairArrivalDialogue);
                auto repairFollow = postBasketball.record();
                auto repairReveal = postBasketball.record();
                auto repairTutorial = postBasketball.record();
                if (repairFollow.integer() != 13 || repairReveal.integer() != 41 || repairTutorial.integer() != 47)
                    throw std::runtime_error("Invalid retail repair tutorial handoff.");
                const auto repairCamera = readCameraCommand(repairFollow, 13);
                repairArrival.followCameraMs = repairArrival.durationMs;
                repairArrival.followCameraTransitionMs = static_cast<uint32_t>(std::max(0, repairCamera.transitionMs));
                const auto repairFade = readFadeCommand(repairReveal, 41, repairArrival.durationMs);
                repairArrival.fades.push_back(repairFade);
                repairArrival.durationMs += repairFade.durationMs;
                const auto repairTutorialText = readScriptTutorial(repairTutorial);
                route.repairTutorial = {0, 0, label(repairTutorialText.title), label(repairTutorialText.text)};
                auto repairSetMe = postBasketball.record();
                auto repairLock = postBasketball.record();
                auto repairApproach = postBasketball.record();
                auto repairUnlock = postBasketball.record();
                auto repairEnter = postBasketball.record();
                auto repairHide = postBasketball.record();
                if (repairSetMe.integer() != 0 || repairLock.integer() != 76 || repairApproach.integer() != 64 ||
                    repairUnlock.integer() != 77 || repairEnter.integer() != 64 || repairHide.integer() != 48)
                    throw std::runtime_error("Invalid retail repair shop tutorial flow.");
                route.repairShopEntrance = makeCheckpoint(readScriptObject(repairSetMe));
                route.repairShopApproach = makeCheckpoint(readCheckpointCommand(repairApproach, 64).object);
                if (readScriptObject(repairLock) != "Me" || readScriptObject(repairUnlock) != "Me" ||
                    readCheckpointCommand(repairEnter, 64).object != "Me")
                    throw std::runtime_error("Retail repair checkpoint commands target different shops.");
                repairHide.finish();
                const auto repairVehicle = findObject(route.postBasketballVehicle).vehicle;
                if (!repairVehicle) throw std::runtime_error("Missing retail repair vehicle definition.");
                // Vehicle::Load copies serialized offset 92 to the repair price field used by Shop::trigger.
                route.repairPriceAtZeroHealth = repairVehicle->vehicleWords[(92 - 72) / 4];
                if (route.repairPriceAtZeroHealth < 0)
                    throw std::runtime_error("Invalid retail vehicle repair price.");

                auto deliveryObjective = postBasketball.record();
                auto deliveryGate = postBasketball.record();
                auto deliveryClearConditions = postBasketball.record();
                if (deliveryObjective.integer() != 66 || deliveryGate.integer() != 105 || deliveryClearConditions.integer() != 68)
                    throw std::runtime_error("Invalid retail car delivery handoff.");
                deliveryClearConditions.finish();
                const auto deliveryObjectiveId = readMissionObjective(deliveryObjective);
                if (!sheetString(deliveryObjectiveId, 4))
                    throw std::runtime_error("Invalid retail car delivery objective.");
                route.deliveryObjective = sheetString(deliveryObjectiveId, 4);
                route.deliveryWait = deliveryGate.remainingBytes();
                const auto deliveryTarget = readCheckpointCommand(deliveryGate, 105);
                if (deliveryTarget.vehicle != route.postBasketballVehicle)
                    throw std::runtime_error("Retail delivery requires a different car.");
                route.deliveryCheckpoint = makeCheckpoint(deliveryTarget.object);
                previousCinematicShot.clear();
                readCinematic(readCinematic, postBasketball, postBasketballLength, 0, route.deliveryClosing,
                              deliveryMoves, deliveryDialogue, deliveryPlacements, &deliveryAnimations,
                              nullptr, nullptr, 67, nullptr, nullptr, true);
                route.deliveryClosing.dialogue = resolveDialogue(deliveryDialogue);
                for (size_t i = 0; i < 2; ++i) {
                    auto unlockDelivery = postBasketball.record();
                    if (unlockDelivery.integer() != 3)
                        throw std::runtime_error("Missing retail delivery mission unlock.");
                    route.deliveryUnlockedScripts.push_back(unlockDelivery.integer());
                    unlockDelivery.finish();
                }

                auto elToro = scripts.script(route.deliveryUnlockedScripts.front());
                const auto elToroLength = elToro.integer();
                auto elToroGate = elToro.record();
                auto elToroFade = elToro.record();
                auto elToroStart = elToro.record();
                if (elToroLength < 3 || elToroGate.integer() != 64 ||
                    elToroFade.integer() != 42 || elToroStart.integer() != 65)
                    throw std::runtime_error("Invalid retail mission entrance after car delivery.");
                route.elToroCheckpointWait = elToroGate.remainingBytes();
                route.elToroCheckpoint = makeCheckpoint(readCheckpointCommand(elToroGate, 64).object);
                route.elToroFadeMs = readFadeCommand(elToroFade, 42, 0).durationMs;
                route.elToroTitle = missionTitle(elToroStart.integer());
                elToroStart.finish();
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                route.elToroIntro.fades.push_back({0, 0, false});
                readCinematic(readCinematic, elToro, elToroLength - 3, 0, route.elToroIntro,
                              elToroMoves, elToroDialogue, elToroPlacements, &elToroAnimations,
                              nullptr, nullptr, 66);
                route.elToroIntro.dialogue = resolveDialogue(elToroDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail script 30 objective.");
                route.elToroObjective = sheetString(*nextMissionObjectiveId, 4);
                auto elToroDestination = elToro.record();
                if (elToroDestination.integer() != 64)
                    throw std::runtime_error("Missing retail script 30 destination.");
                route.elToroDestinationWait = elToroDestination.remainingBytes();
                route.elToroDestination = makeCheckpoint(readCheckpointCommand(elToroDestination, 64).object);
                auto elToroExit = elToro.record();
                if (elToroExit.integer() != 99 || readScriptObject(elToroExit) != "Player")
                    throw std::runtime_error("Missing retail script 30 checkpoint exit.");
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                route.elToroArrival.fades.push_back({0, 0, false});
                readCinematic(readCinematic, elToro, elToroLength, 0, route.elToroArrival,
                              elToroArrivalMoves, elToroArrivalDialogue, elToroArrivalPlacements,
                              &elToroArrivalAnimations, &elToroArrivalMotions, nullptr, 66);
                route.elToroArrival.dialogue = resolveDialogue(elToroArrivalDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail script 30 fight objective.");
                route.elToroFightObjective = sheetString(*nextMissionObjectiveId, 4);
                for (const auto expected : {57u, 46u, 85u, 85u, 91u, 57u}) {
                    auto command = elToro.record();
                    if (command.integer() != expected)
                        throw std::runtime_error("Missing retail script 30 fight command.");
                    auto payload = command.remainingBytes();
                    if (expected == 85) route.elToroFightTargets.push_back(readScriptObject(command));
                    else {
                        if (expected == 57) command.integer();
                        command.finish();
                    }
                    route.elToroFightCommands.emplace_back(expected, std::move(payload));
                }

                previousCinematicShot.clear();
                readCinematic(readCinematic, elToro, elToroLength, 0, route.elToroInterlude,
                              elToroInterludeMoves, elToroInterludeDialogue, elToroInterludePlacements,
                              &elToroInterludeAnimations, nullptr, nullptr, 16);
                route.elToroInterlude.dialogue = resolveDialogue(elToroInterludeDialogue);
                for (const auto expected : {46u, 85u, 85u, 85u, 91u, 57u}) {
                    auto command = elToro.record();
                    if (command.integer() != expected)
                        throw std::runtime_error("Missing retail script 30 second fight command.");
                    auto payload = command.remainingBytes();
                    if (expected == 85) route.elToroSecondFightTargets.push_back(readScriptObject(command));
                    else {
                        if (expected == 57) command.integer();
                        command.finish();
                    }
                    route.elToroSecondFightCommands.emplace_back(expected, std::move(payload));
                }
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                readCinematic(readCinematic, elToro, elToroLength, 0, route.elToroDeparture,
                              elToroDepartureMoves, elToroDepartureDialogue, elToroDeparturePlacements,
                              &elToroDepartureAnimations, &elToroDepartureMotions, nullptr, 66,
                              nullptr, nullptr, false, &route.elToroCooperProtection);
                route.elToroDeparture.dialogue = resolveDialogue(elToroDepartureDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail script 30 drive objective.");
                route.elToroDriveObjective = sheetString(*nextMissionObjectiveId, 4);
                auto elToroDrive = elToro.record();
                if (elToroDrive.integer() != 105) throw std::runtime_error("Missing retail Cooper drive checkpoint.");
                route.elToroDriveWait = elToroDrive.remainingBytes();
                const auto cooperDriveTarget = readCheckpointCommand(elToroDrive, 105);
                if (cooperDriveTarget.vehicle != "aCooper_00" || route.elToroCooperProtection.empty())
                    throw std::runtime_error("Missing retail Cooper requirement or protection.");
                route.elToroDriveCheckpoint = makeCheckpoint(cooperDriveTarget.object);
                auto elToroDriveExit = elToro.record();
                auto elToroClosingFade = elToro.record();
                auto elToroClearConditions = elToro.record();
                if (elToroDriveExit.integer() != 99 || readScriptObject(elToroDriveExit) != "Player" ||
                    elToroClosingFade.integer() != 42 || elToroClearConditions.integer() != 68)
                    throw std::runtime_error("Invalid retail script 30 closing entrance.");
                route.elToroClosingFadeMs = readFadeCommand(elToroClosingFade, 42, 0).durationMs;
                elToroClearConditions.finish();
                previousCinematicShot.clear();
                route.elToroClosing.fades.push_back({0, 0, false});
                readCinematic(readCinematic, elToro, elToroLength, 0, route.elToroClosing,
                              elToroClosingMoves, elToroClosingDialogue, elToroClosingPlacements,
                              &elToroClosingAnimations, &elToroClosingMotions, nullptr, 67, nullptr, nullptr, true);
                route.elToroClosing.dialogue = resolveDialogue(elToroClosingDialogue);
                auto elToroUnlock = elToro.record();
                if (elToroUnlock.integer() != 3)
                    throw std::runtime_error("Missing retail script 30 mission unlock.");
                route.elToroUnlockedScript = elToroUnlock.integer();
                elToroUnlock.finish();

                auto van = scripts.script(*route.elToroUnlockedScript);
                const auto vanLength = van.integer();
                auto vanGate = van.record();
                auto vanFade = van.record();
                auto vanTitle = van.record();
                if (vanLength < 3 || vanGate.integer() != 64 || vanFade.integer() != 42 || vanTitle.integer() != 65)
                    throw std::runtime_error("Invalid retail script 31 entrance.");
                route.vanEntranceWait = vanGate.remainingBytes();
                if (readCheckpointCommand(vanGate, 64).object != route.elToroCheckpoint->name)
                    throw std::runtime_error("Invalid retail script 31 checkpoint.");
                route.vanEntranceFadeMs = readFadeCommand(vanFade, 42, 0).durationMs;
                route.vanMissionTitle = missionTitle(vanTitle.integer());
                vanTitle.finish();
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                route.vanMissionIntro.fades.push_back({0, 0, false});
                readCinematic(readCinematic, van, vanLength - 3, 0, route.vanMissionIntro,
                              vanIntroMoves, vanIntroDialogue, vanIntroPlacements, &vanIntroAnimations,
                              nullptr, nullptr, 66);
                route.vanMissionIntro.dialogue = resolveDialogue(vanIntroDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail script 31 opening objective.");
                route.vanMissionObjective = sheetString(*nextMissionObjectiveId, 4);
                for (const auto expected : {70u, 89u, 57u, 99u}) {
                    auto command = van.record();
                    if (command.integer() != expected)
                        throw std::runtime_error("Invalid retail van acquisition command.");
                    auto payload = command.remainingBytes();
                    if (expected == 70) {
                        const auto condition = readMissionCondition(command, expected);
                        if (!condition || condition->target != "aVan_00")
                            throw std::runtime_error("Invalid retail van protection.");
                    } else if (expected == 57) {
                        command.integer();
                        command.finish();
                    } else if (readScriptObject(command) != "aVan_00") {
                        throw std::runtime_error("Invalid retail van acquisition target.");
                    }
                    route.vanAcquisitionCommands.emplace_back(expected, std::move(payload));
                }
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                readCinematic(readCinematic, van, vanLength, 0, route.vanBriefing,
                              vanBriefingMoves, vanBriefingDialogue, vanBriefingPlacements,
                              nullptr, nullptr, nullptr, 66);
                route.vanBriefing.dialogue = resolveDialogue(vanBriefingDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail script 31 drive objective.");
                route.vanDriveObjective = sheetString(*nextMissionObjectiveId, 4);
                auto vanDrive = van.record();
                if (vanDrive.integer() != 105) throw std::runtime_error("Missing retail van drive checkpoint.");
                route.vanDriveWait = vanDrive.remainingBytes();
                const auto vanTarget = readCheckpointCommand(vanDrive, 105);
                if (vanTarget.vehicle != "aVan_00")
                    throw std::runtime_error("Retail van drive checkpoint requires a different vehicle.");
                route.vanDriveCheckpoint = makeCheckpoint(vanTarget.object);
                auto vanArrivalExit = van.record();
                auto vanArrivalFade = van.record();
                if (vanArrivalExit.integer() != 99 || readScriptObject(vanArrivalExit) != "aVan_00" ||
                    vanArrivalFade.integer() != 42)
                    throw std::runtime_error("Invalid retail van arrival entrance.");
                route.vanArrivalFadeMs = readFadeCommand(vanArrivalFade, 42, 0).durationMs;
                previousCinematicShot.clear();
                auto& vanArrival = route.vanArrival;
                vanArrival.fades.push_back({0, 0, false});
                readCinematic(readCinematic, van, vanLength, 0, vanArrival,
                              vanArrivalMoves, vanArrivalDialogue, vanArrivalPlacements,
                              &vanArrivalAnimations, &vanArrivalMotions, nullptr, 16);
                vanArrival.dialogue = resolveDialogue(vanArrivalDialogue);
                auto vanArrivalStop = van.record();
                auto vanArrivalReveal = van.record();
                if (vanArrivalStop.integer() != 63 || vanArrivalReveal.integer() != 41)
                    throw std::runtime_error("Invalid retail van arrival reveal.");
                vanArrival.audio.push_back(readAudioCommand(vanArrivalStop, 63, vanArrival.durationMs));
                const auto revealVan = readFadeCommand(vanArrivalReveal, 41, vanArrival.durationMs);
                vanArrival.fades.push_back(revealVan);
                vanArrival.durationMs += revealVan.durationMs;
                for (const auto expected : {89u, 57u}) {
                    auto command = van.record();
                    if (command.integer() != expected)
                        throw std::runtime_error("Invalid retail van reentry command.");
                    auto payload = command.remainingBytes();
                    if (expected == 89) {
                        if (readScriptObject(command) != "aVan_00")
                            throw std::runtime_error("Retail van reentry requires a different vehicle.");
                    } else {
                        command.integer();
                        command.finish();
                    }
                    route.vanReentryCommands.emplace_back(expected, std::move(payload));
                }
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                readCinematic(readCinematic, van, vanLength, 0, route.vanReentryBriefing,
                              vanReentryMoves, vanReentryDialogue, vanReentryPlacements,
                              nullptr, nullptr, nullptr, 66);
                route.vanReentryBriefing.dialogue = resolveDialogue(vanReentryDialogue);
                auto vanSecondDrive = van.record();
                if (nextMissionObjectiveId != std::optional<uint32_t>{0x40b2} || vanSecondDrive.integer() != 105)
                    throw std::runtime_error("Missing retail second van drive objective or checkpoint.");
                route.vanSecondDriveWait = vanSecondDrive.remainingBytes();
                const auto vanSecondTarget = readCheckpointCommand(vanSecondDrive, 105);
                if (vanSecondTarget.vehicle != "aVan_00")
                    throw std::runtime_error("Retail second van drive requires a different vehicle.");
                route.vanSecondDriveCheckpoint = makeCheckpoint(vanSecondTarget.object);
                auto secondVanExit = van.record();
                auto secondVanFade = van.record();
                if (secondVanExit.integer() != 99 || readScriptObject(secondVanExit) != "aVan_00" ||
                    secondVanFade.integer() != 42)
                    throw std::runtime_error("Invalid retail second van arrival entrance.");
                route.vanSecondArrivalFadeMs = readFadeCommand(secondVanFade, 42, 0).durationMs;
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                route.vanSecondArrival.fades.push_back({0, 0, false});
                readCinematic(readCinematic, van, vanLength, 0, route.vanSecondArrival,
                              vanSecondArrivalMoves, vanSecondArrivalDialogue, vanSecondArrivalPlacements,
                              &vanSecondArrivalAnimations, &vanSecondArrivalMotions, nullptr, 66);
                route.vanSecondArrival.dialogue = resolveDialogue(vanSecondArrivalDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail script 31 protection objective.");
                route.vanProtectObjective = sheetString(*nextMissionObjectiveId, 4);
                for (const auto expected : {69u, 69u, 25u, 25u, 57u, 29u, 85u, 29u, 85u, 91u, 57u}) {
                    auto command = van.record();
                    if (command.integer() != expected)
                        throw std::runtime_error("Invalid retail script 31 protection encounter command.");
                    auto payload = command.remainingBytes();
                    if (expected == 25) {
                        vanProtectionMotions.push_back({0, command.string(), command.string(), false, false});
                        command.finish();
                        continue;
                    }
                    if (expected == 69) {
                        const auto condition = readMissionCondition(command, expected);
                        if (!condition || (condition->target != "Juan_00" && condition->target != "YakuzaB_00"))
                            throw std::runtime_error("Invalid retail script 31 protected actor.");
                    } else if (expected == 29) {
                        if (readActorAttack(command).target != "Juan_00")
                            throw std::runtime_error("Invalid retail script 31 attacker target.");
                    } else if (expected == 85) {
                        readScriptObject(command);
                    } else {
                        if (expected == 57) command.integer();
                        command.finish();
                    }
                    route.vanProtectionCommands.emplace_back(expected, std::move(payload));
                }

                auto& handshake = route.vanHandshake;
                previousCinematicShot.clear();
                readCinematic(readCinematic, van, vanLength, 0, handshake,
                              vanHandshakeMoves, vanHandshakeDialogue, vanHandshakePlacements,
                              &vanHandshakeAnimations, &vanHandshakeMotions, nullptr, 16,
                              nullptr, nullptr, false, nullptr, &route.vanHandshakeEntryMs);
                handshake.dialogue = resolveDialogue(vanHandshakeDialogue);
                auto handshakeStop = van.record();
                auto handshakeHud = van.record();
                auto handshakeReveal = van.record();
                auto handshakeClear = van.record();
                if (handshakeStop.integer() != 63 || handshakeHud.integer() != 81 ||
                    handshakeReveal.integer() != 41 || handshakeClear.integer() != 68 || !route.vanHandshakeEntryMs)
                    throw std::runtime_error("Invalid retail script 31 handshake handoff.");
                handshakeHud.finish();
                handshakeClear.finish();
                handshake.audio.push_back(readAudioCommand(handshakeStop, 63, handshake.durationMs));
                const auto handshakeFade = readFadeCommand(handshakeReveal, 41, handshake.durationMs);
                handshake.fades.push_back(handshakeFade);
                handshake.durationMs += handshakeFade.durationMs;
                for (const auto expected : {89u, 22u, 22u, 57u, 70u}) {
                    auto command = van.record();
                    if (command.integer() != expected)
                        throw std::runtime_error("Invalid retail script 31 post-handshake command.");
                    auto payload = command.remainingBytes();
                    if (expected == 89) {
                        if (readScriptObject(command) != "aVan_00")
                            throw std::runtime_error("Invalid retail post-handshake vehicle.");
                    } else if (expected == 22) {
                        readActorPlacement(command, expected);
                    } else if (expected == 70) {
                        const auto condition = readMissionCondition(command, expected);
                        if (!condition || condition->target != "aVan_00")
                            throw std::runtime_error("Missing retail post-handshake van protection.");
                    } else {
                        command.integer();
                        command.finish();
                    }
                    route.vanHandshakeCommands.emplace_back(expected, std::move(payload));
                }
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                readCinematic(readCinematic, van, vanLength, 0, route.vanHandshakeBriefing,
                              vanHandshakeBriefingMoves, vanHandshakeBriefingDialogue, vanHandshakeBriefingPlacements,
                              nullptr, nullptr, nullptr, 66);
                route.vanHandshakeBriefing.dialogue = resolveDialogue(vanHandshakeBriefingDialogue);
                auto vanThirdDrive = van.record();
                if (nextMissionObjectiveId != std::optional<uint32_t>{0x40b2} || vanThirdDrive.integer() != 105)
                    throw std::runtime_error("Invalid retail third van drive objective.");
                route.vanThirdDriveWait = vanThirdDrive.remainingBytes();
                const auto thirdTarget = readCheckpointCommand(vanThirdDrive, 105);
                if (thirdTarget.vehicle != "aVan_00")
                    throw std::runtime_error("Retail third van drive requires a different vehicle.");
                route.vanThirdDriveCheckpoint = makeCheckpoint(thirdTarget.object);
                auto thirdVanExit = van.record();
                auto thirdVanFade = van.record();
                if (thirdVanExit.integer() != 99 || readScriptObject(thirdVanExit) != "aVan_00" ||
                    thirdVanFade.integer() != 42)
                    throw std::runtime_error("Invalid retail third van arrival entrance.");
                route.vanThirdArrivalFadeMs = readFadeCommand(thirdVanFade, 42, 0).durationMs;
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                route.vanThirdArrival.fades.push_back({0, 0, false});
                readCinematic(readCinematic, van, vanLength, 0, route.vanThirdArrival,
                              vanThirdArrivalMoves, vanThirdArrivalDialogue, vanThirdArrivalPlacements,
                              nullptr, nullptr, nullptr, 66);
                route.vanThirdArrival.dialogue = resolveDialogue(vanThirdArrivalDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4))
                    throw std::runtime_error("Invalid retail van police wait objective.");
                route.vanPoliceWaitObjective = sheetString(*nextMissionObjectiveId, 4);
                auto policeWait = van.record();
                if (policeWait.integer() != 57) throw std::runtime_error("Missing retail police wait.");
                route.vanPoliceWait = policeWait.remainingBytes();
                policeWait.integer();
                policeWait.finish();
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                readCinematic(readCinematic, van, vanLength, 0, route.vanPoliceReveal,
                              vanPoliceMoves, vanPoliceDialogue, vanPolicePlacements,
                              &vanPoliceAnimations, nullptr, nullptr, 66,
                              nullptr, nullptr, true, nullptr, nullptr, &route.vanPoliceWantedLevel);
                route.vanPoliceReveal.dialogue = resolveDialogue(vanPoliceDialogue);
                if (!nextMissionObjectiveId || !sheetString(*nextMissionObjectiveId, 4) || !route.vanPoliceWantedLevel)
                    throw std::runtime_error("Missing retail police reveal objective or wanted level.");
                route.vanPoliceObjective = sheetString(*nextMissionObjectiveId, 4);
                const auto vanObjective = [&](uint32_t id) -> std::string {
                    if (!sheetString(id, 4))
                        throw std::runtime_error("Invalid retail post-pursuit objective.");
                    return sheetString(id, 4);
                };
                for (const auto expected : {89u, 66u, 90u, 66u, 57u}) {
                    auto command = van.record();
                    if (command.integer() != expected)
                        throw std::runtime_error("Invalid retail script 31 police escape command.");
                    auto payload = command.remainingBytes();
                    if (expected == 89) {
                        if (readScriptObject(command) != "aVan_00")
                            throw std::runtime_error("Invalid retail police escape vehicle.");
                    } else if (expected == 66) {
                        const auto id = readMissionObjective(command);
                        if (route.vanPoliceEscapeCommands.size() == 1) route.vanLosePoliceObjective = vanObjective(id);
                        else {
                            route.vanEscapeClearedObjectiveId = id;
                            route.vanEscapeClearedObjective = vanObjective(id);
                        }
                    } else {
                        const auto value = command.signedInteger();
                        if ((expected == 90 && value != 0) || (expected == 57 && value < 0))
                            throw std::runtime_error("Invalid retail wanted level escape value.");
                        command.finish();
                    }
                    route.vanPoliceEscapeCommands.emplace_back(expected, std::move(payload));
                }
                // OG-291: the debrief is hand-read (not through readCinematic); its entrance is the
                // run from the WaitWantedLevel to the Dialog (script 31 189-193).
                route.vanEscapeDebrief.entrance = scripts.sceneEntrance(van.position());
                auto enter = van.record(), leaveVehicle = van.record(), debrief = van.record(), endDebrief = van.record();
                if (enter.integer() != 15 || leaveVehicle.integer() != 99 ||
                    readScriptObject(leaveVehicle) != "Player" || debrief.integer() != 56 || endDebrief.integer() != 16)
                    throw std::runtime_error("Missing retail van escape debrief.");
                enter.finish();
                endDebrief.finish();
                // OG-505: 15 at the scene start; the 16 after the Dialog is the scene's last command (as it leaves).
                route.vanEscapeDebrief.cinematicStart = CityMissionCinematic::CinematicCommand{};
                const auto line = readDialogueCommand(debrief);
                route.vanEscapeDebrief.dialogue = resolveDialogue({
                    {0, static_cast<uint32_t>(std::max(0, line.durationMs)), line.textId, line.speaker}});
                auto fourthObjective = van.record(), fourthDrive = van.record();
                if (fourthObjective.integer() != 66 || fourthDrive.integer() != 105)
                    throw std::runtime_error("Missing retail fourth van drive.");
                route.vanFourthDriveObjective = vanObjective(readMissionObjective(fourthObjective));
                route.vanFourthDriveWait = fourthDrive.remainingBytes();
                const auto fourthCheckpoint = readCheckpointCommand(fourthDrive, 105);
                if (fourthCheckpoint.vehicle != "aVan_00")
                    throw std::runtime_error("Retail fourth van drive requires a different vehicle.");
                route.vanFourthDriveCheckpoint = makeCheckpoint(fourthCheckpoint.object);
                auto fourthExit = van.record(), fourthFade = van.record();
                if (fourthExit.integer() != 99 || readScriptObject(fourthExit) != fourthCheckpoint.vehicle ||
                    fourthFade.integer() != 42)
                    throw std::runtime_error("Invalid retail fourth van arrival entrance.");
                route.vanFourthArrivalFadeMs = readFadeCommand(fourthFade, 42, 0).durationMs;
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                route.vanFourthArrival.fades.push_back({0, 0, false});
                readCinematic(readCinematic, van, vanLength, 0, route.vanFourthArrival,
                              vanFourthArrivalMoves, vanFourthArrivalDialogue, vanFourthArrivalPlacements,
                              &vanFourthArrivalAnimations, &vanFourthArrivalMotions, nullptr, 66);
                route.vanFourthArrival.dialogue = resolveDialogue(vanFourthArrivalDialogue);
                if (!nextMissionObjectiveId)
                    throw std::runtime_error("Missing retail final van entry objective.");
                route.vanFinalEntryObjective = vanObjective(*nextMissionObjectiveId);
                auto finalEntry = van.record();
                if (finalEntry.integer() != 89)
                    throw std::runtime_error("Missing retail final van entry wait.");
                route.vanFinalEntryWait = finalEntry.remainingBytes();
                if (readScriptObject(finalEntry) != fourthCheckpoint.vehicle)
                    throw std::runtime_error("Unexpected vehicle for retail final van entry.");
                auto closingFade = van.record(), clearVanProtection = van.record();
                if (closingFade.integer() != 42 || clearVanProtection.integer() != 68)
                    throw std::runtime_error("Invalid retail van closing entrance.");
                route.vanClosingFadeMs = readFadeCommand(closingFade, 42, 0).durationMs;
                clearVanProtection.finish();
                std::vector<NamedMove> vanClosingMoves;
                std::vector<DialogueCommand> vanClosingDialogue;
                std::vector<std::pair<uint32_t, CityScriptActorPlacement>> vanClosingPlacements;
                route.vanClosing.fades.push_back({0, 0, false});
                readCinematic(readCinematic, van, vanLength, 0, route.vanClosing, vanClosingMoves,
                              vanClosingDialogue, vanClosingPlacements, nullptr, nullptr, nullptr, 67,
                              nullptr, nullptr, true);
                route.vanClosing.dialogue = resolveDialogue(vanClosingDialogue);
                auto unlockAfterVan = van.record();
                if (unlockAfterVan.integer() != 3)
                    throw std::runtime_error("Missing retail mission unlock after the van.");
                route.vanUnlockedScript = unlockAfterVan.integer();
                unlockAfterVan.finish();
                if (!vanClosingMoves.empty() || !vanClosingPlacements.empty())
                    throw std::runtime_error("Unexpected retail van closing staging.");
                auto unlockedVanScript = scripts.script(route.vanUnlockedScript);
                const auto unlockedCount = unlockedVanScript.integer();
                if (unlockedCount < 4) throw std::runtime_error("Truncated Script 19.");
                auto unlockedVanGate = unlockedVanScript.record();
                if (unlockedVanGate.integer() != 64)
                    throw std::runtime_error("Missing retail checkpoint after the van.");
                route.vanUnlockedWait = unlockedVanGate.remainingBytes();
                if (readCheckpointCommand(unlockedVanGate, 64).object != route.elToroCheckpoint->name)
                    throw std::runtime_error("Unexpected retail checkpoint after the van.");
                auto introFade = unlockedVanScript.record(), introTitle = unlockedVanScript.record();
                if (introFade.integer() != 42 || introTitle.integer() != 65)
                    throw std::runtime_error("Invalid Script 19 entrance.");
                route.script19EntranceFadeMs = readFadeCommand(introFade, 42, 0).durationMs;
                route.script19Title = missionTitle(introTitle.integer());
                introTitle.finish();
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                route.script19Intro.fades.push_back({0, 0, false});
                readCinematic(readCinematic, unlockedVanScript, unlockedCount - 3, 0, route.script19Intro,
                              script19Moves, script19Dialogue, script19Placements,
                              &script19Animations, nullptr, nullptr, 66);
                route.script19Intro.dialogue = resolveDialogue(script19Dialogue);
                if (!nextMissionObjectiveId)
                    throw std::runtime_error("Missing Script 19 vehicle objective.");
                route.script19VehicleObjective = vanObjective(*nextMissionObjectiveId);
                for (const auto expected : {70u, 89u, 66u, 105u}) {
                    auto command = unlockedVanScript.record();
                    if (command.integer() != expected)
                        throw std::runtime_error("Invalid Script 19 drive command.");
                    auto payload = command.remainingBytes();
                    if (expected == 70) {
                        const auto condition = readMissionCondition(command, expected);
                        if (!condition || condition->target != route.postBasketballVehicle)
                            throw std::runtime_error("Script 19 protects an unexpected vehicle.");
                    } else if (expected == 89) {
                        if (readScriptObject(command) != route.postBasketballVehicle)
                            throw std::runtime_error("Script 19 requires an unexpected vehicle.");
                    } else if (expected == 66) {
                        route.script19DriveObjective = vanObjective(readMissionObjective(command));
                    } else {
                        const auto target = readCheckpointCommand(command, expected);
                        if (target.vehicle != route.postBasketballVehicle)
                            throw std::runtime_error("Script 19 checkpoint requires an unexpected vehicle.");
                        route.script19DriveCheckpoint = makeCheckpoint(target.object);
                    }
                    route.script19DriveCommands.emplace_back(expected, std::move(payload));
                }
                auto script19Fade = unlockedVanScript.record(), script19Wait = unlockedVanScript.record();
                auto script19Exit = unlockedVanScript.record();
                if (script19Fade.integer() != 42 || script19Wait.integer() != 57 ||
                    script19Exit.integer() != 99 || readScriptObject(script19Exit) != "Player")
                    throw std::runtime_error("Invalid Script 19 arrival entrance.");
                route.script19ArrivalFadeMs = readFadeCommand(script19Fade, 42, 0).durationMs;
                route.script19ArrivalWaitMs = script19Wait.integer();
                script19Wait.finish();
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                route.script19Arrival.fades.push_back({0, 0, false});
                readCinematic(readCinematic, unlockedVanScript, unlockedCount, 0, route.script19Arrival,
                              script19ArrivalMoves, script19ArrivalDialogue, script19ArrivalPlacements,
                              &script19ArrivalAnimations, &script19ArrivalMotions, nullptr, 66);
                route.script19Arrival.dialogue = resolveDialogue(script19ArrivalDialogue);
                if (!nextMissionObjectiveId)
                    throw std::runtime_error("Missing Script 19 arrival objective.");
                route.script19FightObjective = vanObjective(*nextMissionObjectiveId);
                for (const auto expected : {85u, 57u, 85u, 91u, 57u}) {
                    auto command = unlockedVanScript.record();
                    if (command.integer() != expected)
                        throw std::runtime_error("Invalid Script 19 first fight command.");
                    auto payload = command.remainingBytes();
                    if (expected == 85) {
                        const auto target = readScriptObject(command);
                        const auto name = route.script19FightCommands.empty() ? "Loco_00" : "Loco_01";
                        if (target != name) throw std::runtime_error("Unexpected Script 19 first fight target.");
                    } else {
                        if (expected == 57 && command.signedInteger() < 0)
                            throw std::runtime_error("Invalid Script 19 fight delay.");
                        command.finish();
                    }
                    route.script19FightCommands.emplace_back(expected, std::move(payload));
                }
                auto script19InterludeFade = unlockedVanScript.record();
                auto script19InterludeExit = unlockedVanScript.record();
                if (script19InterludeFade.integer() != 42 || script19InterludeExit.integer() != 99 ||
                    readScriptObject(script19InterludeExit) != "Player")
                    throw std::runtime_error("Invalid Script 19 interlude entrance.");
                route.script19InterludeFadeMs = readFadeCommand(script19InterludeFade, 42, 0).durationMs;
                std::vector<NamedMove> script19InterludeMoves;
                std::vector<DialogueCommand> script19InterludeDialogue;
                std::vector<std::pair<uint32_t, CityScriptActorPlacement>> script19InterludePlacements;
                route.script19Interlude.fades.push_back({0, 0, false});
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                readCinematic(readCinematic, unlockedVanScript, unlockedCount, 0, route.script19Interlude,
                              script19InterludeMoves, script19InterludeDialogue, script19InterludePlacements,
                              nullptr, nullptr, nullptr, 66, nullptr, nullptr, true);
                if (!script19InterludeMoves.empty() || !script19InterludePlacements.empty() ||
                    !nextMissionObjectiveId || vanObjective(*nextMissionObjectiveId) != route.script19FightObjective)
                    throw std::runtime_error("Invalid Script 19 interlude handoff.");
                route.script19Interlude.dialogue = resolveDialogue(script19InterludeDialogue);
                const auto readFightPlacements = [&](const auto& names, auto& placements) {
                    for (const auto* name : names) {
                        auto command = unlockedVanScript.record();
                        if (command.integer() != 21) throw std::runtime_error("Missing Script 19 fight placement.");
                        auto placement = readActorPlacement(command, 21);
                        if (placement.actor != name) throw std::runtime_error("Unexpected Script 19 fight actor.");
                        placements.emplace_back(0, std::move(placement));
                    }
                };
                const auto readFightCommands = [&](const auto& names, auto& commands) {
                    const auto capture = [&](uint32_t opcode, const char* actor = nullptr) {
                        auto command = unlockedVanScript.record();
                        if (command.integer() != opcode)
                            throw std::runtime_error("Invalid Script 19 fight command.");
                        auto payload = command.remainingBytes();
                        if (actor) {
                            if (readScriptObject(command) != actor)
                                throw std::runtime_error("Unexpected Script 19 fight target.");
                        } else {
                            if (opcode == 57 && command.signedInteger() < 0)
                                throw std::runtime_error("Invalid Script 19 fight delay.");
                            command.finish();
                        }
                        commands.emplace_back(opcode, std::move(payload));
                    };
                    for (const auto* name : names) capture(85, name);
                    capture(46);
                    capture(91);
                    for (const auto* name : names) capture(23, name);
                    capture(57);
                };
                constexpr std::array secondFightNames{"Loco_02", "Loco_03", "Loco_04"};
                readFightPlacements(secondFightNames, script19SecondFightPlacements);
                auto secondFightFade = unlockedVanScript.record();
                if (secondFightFade.integer() != 41) throw std::runtime_error("Missing Script 19 second fight fade.");
                route.script19SecondFightFadeMs = readFadeCommand(secondFightFade, 41, 0).durationMs;
                readFightCommands(secondFightNames, route.script19SecondFightCommands);
                route.script19SecondDebrief.entrance = scripts.sceneEntrance(unlockedVanScript.position());
                auto secondExit = unlockedVanScript.record(), secondBegin = unlockedVanScript.record();
                auto secondDialogue = unlockedVanScript.record(), secondEnd = unlockedVanScript.record();
                if (secondExit.integer() != 99 || readScriptObject(secondExit) != "Player" ||
                    secondBegin.integer() != 15 || secondDialogue.integer() != 56 || secondEnd.integer() != 16)
                    throw std::runtime_error("Missing Script 19 second fight dialogue.");
                secondBegin.finish();
                secondEnd.finish();
                // OG-505: 15 at the scene start; the 16 after the Dialog is the scene's last command (as it leaves).
                route.script19SecondDebrief.cinematicStart = CityMissionCinematic::CinematicCommand{};
                const auto secondLine = readDialogueCommand(secondDialogue);
                route.script19SecondDebrief.dialogue = resolveDialogue({
                    {0, static_cast<uint32_t>(std::max(0, secondLine.durationMs)), secondLine.textId, secondLine.speaker}});
                constexpr std::array thirdFightNames{"LocoGuard_00", "LocoGuard_01", "LocoGuard_02", "LocoGuard_03"};
                readFightPlacements(thirdFightNames, script19ThirdFightPlacements);
                readFightCommands(thirdFightNames, route.script19ThirdFightCommands);
                auto returnObjective = unlockedVanScript.record(), returnCheckpoint = unlockedVanScript.record();
                if (returnObjective.integer() != 66 || returnCheckpoint.integer() != 64)
                    throw std::runtime_error("Missing Script 19 return objective or checkpoint.");
                auto objectivePayload = returnObjective.remainingBytes();
                auto checkpointPayload = returnCheckpoint.remainingBytes();
                route.script19ReturnObjective = vanObjective(readMissionObjective(returnObjective));
                route.script19ReturnCheckpoint = makeCheckpoint(readCheckpointCommand(returnCheckpoint, 64).object);
                route.script19ThirdFightCommands.emplace_back(66, std::move(objectivePayload));
                route.script19ThirdFightCommands.emplace_back(64, std::move(checkpointPayload));
                auto script19EndFade = unlockedVanScript.record(), script19EndWait = unlockedVanScript.record();
                auto clearCarProtection = unlockedVanScript.record(), disableScript19Car = unlockedVanScript.record();
                if (script19EndFade.integer() != 42 || script19EndWait.integer() != 57 ||
                    clearCarProtection.integer() != 68 || disableScript19Car.integer() != 23 ||
                    readScriptObject(disableScript19Car) != route.postBasketballVehicle)
                    throw std::runtime_error("Invalid Script 19 closing entrance.");
                route.script19ClosingFadeMs = readFadeCommand(script19EndFade, 42, 0).durationMs;
                route.script19ClosingWaitMs = script19EndWait.integer();
                script19EndWait.finish();
                clearCarProtection.finish();
                previousCinematicShot.clear();
                route.script19Closing.fades.push_back({0, 0, false});
                readCinematic(readCinematic, unlockedVanScript, unlockedCount, 0, route.script19Closing,
                              script19ClosingMoves, script19ClosingDialogue, script19ClosingPlacements,
                              &script19ClosingAnimations, &script19ClosingMotions, nullptr, 67);
                route.script19Closing.dialogue = resolveDialogue(script19ClosingDialogue);
                route.script19MissionOverMs = route.script19Closing.durationMs;
                auto unlockAfterScript19 = unlockedVanScript.record(), closingExit = unlockedVanScript.record();
                auto closingCamera = unlockedVanScript.record(), closingReveal = unlockedVanScript.record();
                if (unlockAfterScript19.integer() != 3 || closingExit.integer() != 16 ||
                    closingCamera.integer() != 13 || closingReveal.integer() != 41)
                    throw std::runtime_error("Invalid Script 19 closing handoff.");
                route.script19UnlockedScript = unlockAfterScript19.integer();
                unlockAfterScript19.finish();
                closingExit.finish();
                // OG-505: the 16 after the UnlockScript, at the MissionOver's time (before the reveal fade).
                route.script19Closing.cinematicEnd = CityMissionCinematic::CinematicCommand{
                    route.script19MissionOverMs, route.script19Closing.pathWaits.size(), route.script19Closing.stopWaits.size()};
                const auto closingFollow = readCameraCommand(closingCamera, 13);
                route.script19Closing.followCameraMs = route.script19MissionOverMs;
                route.script19Closing.followCameraTransitionMs = static_cast<uint32_t>(std::max(0, closingFollow.transitionMs));
                const auto script19Reveal = readFadeCommand(closingReveal, 41, route.script19MissionOverMs);
                route.script19Closing.fades.push_back(script19Reveal);
                route.script19Closing.durationMs += script19Reveal.durationMs;
                auto nextScript = scripts.script(route.script19UnlockedScript);
                const auto script20Count = nextScript.integer();
                if (script20Count < 4) throw std::runtime_error("Truncated Script 20.");
                auto nextGate = nextScript.record();
                if (nextGate.integer() != 64) throw std::runtime_error("Missing Script 20 start checkpoint.");
                route.script19UnlockedWait = nextGate.remainingBytes();
                if (readCheckpointCommand(nextGate, 64).object != route.elToroCheckpoint->name)
                    throw std::runtime_error("Unexpected Script 20 start checkpoint.");
                auto script20Fade = nextScript.record(), script20Title = nextScript.record();
                if (script20Fade.integer() != 42 || script20Title.integer() != 65)
                    throw std::runtime_error("Invalid Script 20 entrance.");
                route.script20EntranceFadeMs = readFadeCommand(script20Fade, 42, 0).durationMs;
                route.script20Title = missionTitle(script20Title.integer());
                script20Title.finish();
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                route.script20Intro.fades.push_back({0, 0, false});
                readCinematic(readCinematic, nextScript, script20Count - 3, 0, route.script20Intro,
                              script20Moves, script20Dialogue, script20Placements, &script20Animations,
                              nullptr, nullptr, 66);
                route.script20Intro.dialogue = resolveDialogue(script20Dialogue);
                if (!nextMissionObjectiveId) throw std::runtime_error("Missing Script 20 drive objective.");
                route.script20DriveObjective = vanObjective(*nextMissionObjectiveId);
                auto script20Entry = nextScript.record(), script20Drive = nextScript.record();
                if (script20Entry.integer() != 89 || script20Drive.integer() != 105)
                    throw std::runtime_error("Invalid Script 20 vehicle entry or drive checkpoint.");
                auto entryPayload = script20Entry.remainingBytes();
                auto script20DrivePayload = script20Drive.remainingBytes();
                if (readScriptObject(script20Entry) != route.postBasketballVehicle)
                    throw std::runtime_error("Unexpected Script 20 vehicle.");
                const auto script20Target = readCheckpointCommand(script20Drive, 105);
                if (script20Target.vehicle != route.postBasketballVehicle)
                    throw std::runtime_error("Script 20 checkpoint requires an unexpected vehicle.");
                route.script20DriveCheckpoint = makeCheckpoint(script20Target.object);
                route.script20DriveCommands.emplace_back(89, std::move(entryPayload));
                route.script20DriveCommands.emplace_back(105, std::move(script20DrivePayload));
                auto script20ArrivalFade = nextScript.record();
                if (script20ArrivalFade.integer() != 42)
                    throw std::runtime_error("Missing Script 20 arrival fade.");
                route.script20ArrivalFadeMs = readFadeCommand(script20ArrivalFade, 42, 0).durationMs;
                previousCinematicShot.clear();
                route.script20Arrival.fades.push_back({0, 0, false});
                nextMissionObjectiveId.reset();
                readCinematic(readCinematic, nextScript, script20Count, 0, route.script20Arrival,
                              script20ArrivalMoves, script20ArrivalDialogue, script20ArrivalPlacements,
                              &script20ArrivalAnimations, &script20ArrivalMotions, nullptr, 66);
                route.script20Arrival.dialogue = resolveDialogue(script20ArrivalDialogue);
                if (!nextMissionObjectiveId) throw std::runtime_error("Missing Script 20 fight objective.");
                route.script20FightObjective = vanObjective(*nextMissionObjectiveId);
                auto& fight = route.script20FightCommands;
                const auto& tags = route.script20Arrival.killTags;
                if (tags.size() != 4) throw std::runtime_error("Invalid Script 20 kill target count.");
                for (const auto& payload : tags) {
                    const auto target = decodeCityKillTarget({85, payload});
                    if (route.script20Arrival.npcWeapons.count(target) == 0)
                        throw std::runtime_error("Missing Script 20 opponent weapon.");
                    fight.emplace_back(85, payload);
                }
                for (const auto& name : {"Juan_00", "LC_00", "ElToro_00"}) {
                    auto protect = nextScript.record();
                    if (protect.integer() != 69) throw std::runtime_error("Missing Script 20 ally protection.");
                    auto payload = protect.remainingBytes();
                    const auto condition = readMissionCondition(protect, 69);
                    if (!condition || condition->target != name)
                        throw std::runtime_error("Unexpected Script 20 ally protection.");
                    fight.emplace_back(69, std::move(payload));
                }
                for (const auto expected : {46u, 91u, 57u}) {
                    auto command = nextScript.record();
                    if (command.integer() != expected) throw std::runtime_error("Invalid Script 20 fight handoff.");
                    auto payload = command.remainingBytes();
                    if (expected == 57) command.integer();
                    command.finish();
                    fight.emplace_back(expected, std::move(payload));
                }
                auto transition = nextScript.record(), interludeExit = nextScript.record();
                if (transition.integer() != 15 || interludeExit.integer() != 99 ||
                    readScriptObject(interludeExit) != "Player")
                    throw std::runtime_error("Invalid Script 20 second encounter entrance.");
                transition.finish();
                route.script20Interlude.cinematicStart = CityMissionCinematic::CinematicCommand{}; // OG-505: the 15 before the scene's StopObject
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                readCinematic(readCinematic, nextScript, script20Count, 0, route.script20Interlude,
                              script20InterludeMoves, script20InterludeDialogue, script20InterludePlacements,
                              &script20InterludeAnimations, &script20InterludeMotions, nullptr, 66);
                route.script20Interlude.dialogue = resolveDialogue(script20InterludeDialogue);
                if (!nextMissionObjectiveId || vanObjective(*nextMissionObjectiveId) != route.script20FightObjective)
                    throw std::runtime_error("Unexpected Script 20 second fight objective.");
                for (const auto expected : {85u, 85u, 85u, 85u, 57u, 46u, 91u, 68u}) {
                    auto command = nextScript.record();
                    if (command.integer() != expected)
                        throw std::runtime_error("Invalid Script 20 second fight command.");
                    auto payload = command.remainingBytes();
                    if (expected == 85) {
                        const auto target = readScriptObject(command);
                        if (!route.script20Interlude.npcWeapons.count(target) ||
                            !route.script20Arrival.npcWeapons.count(target) ||
                            route.script20Interlude.npcWeapons.at(target) != route.script20Arrival.npcWeapons.at(target))
                            throw std::runtime_error("Unexpected Script 20 second fight weapon or actor.");
                    }
                    if (expected == 57) command.integer();
                    command.finish();
                    route.script20SecondFightCommands.emplace_back(expected, std::move(payload));
                }
                auto retreatTransition = nextScript.record();
                if (retreatTransition.integer() != 15) throw std::runtime_error("Missing Script 20 retreat cinematic.");
                retreatTransition.finish();
                route.script20Retreat.cinematicStart = CityMissionCinematic::CinematicCommand{}; // OG-505: the 15 just before the scene's first command
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                readCinematic(readCinematic, nextScript, script20Count, 0, route.script20Retreat,
                              script20RetreatMoves, script20RetreatDialogue, script20RetreatPlacements,
                              &script20RetreatAnimations, &script20RetreatMotions, nullptr, 66, nullptr, nullptr, true);
                route.script20Retreat.dialogue = resolveDialogue(script20RetreatDialogue);
                if (!nextMissionObjectiveId) throw std::runtime_error("Missing Script 20 retreat objective.");
                route.script20RetreatObjective = vanObjective(*nextMissionObjectiveId);
                for (const auto expected : {57u, 29u, 29u, 29u, 29u, 101u, 23u, 101u, 23u, 101u, 23u, 101u, 23u}) {
                    auto command = nextScript.record();
                    if (command.integer() != expected) throw std::runtime_error("Invalid Script 20 retreat command.");
                    auto payload = command.remainingBytes();
                    if (expected == 57) command.integer();
                    else if (expected == 29) {
                        const auto attack = readActorAttack(command);
                        if (attack.target != "Player" || !route.script20Retreat.npcWeapons.count(attack.attacker))
                            throw std::runtime_error("Unexpected Script 20 retreat attacker.");
                    } else if (expected == 101) readWaitEscape(command);
                    else readScriptObject(command);
                    command.finish();
                    route.script20RetreatCommands.emplace_back(expected, std::move(payload));
                }
                route.script20Closing.entrance = scripts.sceneEntrance(nextScript.position());
                auto closingTransition = nextScript.record(), script20ClosingExit = nextScript.record(),
                    closingLine = nextScript.record(), closingEnd = nextScript.record(), closingUnlock = nextScript.record();
                if (closingTransition.integer() != 15 || script20ClosingExit.integer() != 99 ||
                    readScriptObject(script20ClosingExit) != "Player" || closingLine.integer() != 56 ||
                    closingEnd.integer() != 16 || closingUnlock.integer() != 3)
                    throw std::runtime_error("Invalid Script 20 closing sequence.");
                closingTransition.finish();
                closingEnd.finish();
                // OG-505: 15 at the scene start; the 16 after the Dialog is the scene's last command (as it leaves).
                route.script20Closing.cinematicStart = CityMissionCinematic::CinematicCommand{};
                const auto closingDialogue = readDialogueCommand(closingLine);
                route.script20Closing.dialogue = resolveDialogue({
                    {0, static_cast<uint32_t>(std::max(0, closingDialogue.durationMs)), closingDialogue.textId, closingDialogue.speaker}});
                route.script20UnlockedScript = closingUnlock.integer();
                closingUnlock.finish();
                auto unlockedScript = scripts.script(route.script20UnlockedScript);
                const auto script32Count = unlockedScript.integer();
                if (script32Count < 4) throw std::runtime_error("Truncated Script 32 handoff.");
                auto nextObjective = unlockedScript.record(), nextCheckpoint = unlockedScript.record();
                if (nextObjective.integer() != 66 || nextCheckpoint.integer() != 64)
                    throw std::runtime_error("Invalid Script 32 handoff.");
                const auto script32ObjectiveId = readMissionObjective(nextObjective);
                if (!sheetString(script32ObjectiveId, 6))
                    throw std::runtime_error("Invalid retail Script 32 objective.");
                route.script32Objective = sheetString(script32ObjectiveId, 6);
                route.script32CheckpointWait = nextCheckpoint.remainingBytes();
                route.script32Checkpoint = makeCheckpoint(readCheckpointCommand(nextCheckpoint, 64).object);
                auto script32Fade = unlockedScript.record();
                if (script32Fade.integer() != 42) throw std::runtime_error("Missing Script 32 entrance fade.");
                route.script32EntranceFadeMs = readFadeCommand(script32Fade, 42, 0).durationMs;
                previousCinematicShot.clear();
                route.script32Intro.fades.push_back({0, 0, false});
                readCinematic(readCinematic, unlockedScript, script32Count - 3, 0, route.script32Intro,
                              script32Moves, script32Dialogue, script32Placements,
                              &script32Animations, &script32Motions, nullptr, 113);
                for (const auto& [time, duration, id, portrait] : script32Dialogue) {
                    const char* text = sheetString(id, 6);
                    if (!text) throw std::runtime_error("Invalid retail Script 32 dialogue.");
                    route.script32Intro.dialogue.push_back({time, duration, {}, text, portrait});
                }
                if (!route.script32Intro.missionOverMs)
                    throw std::runtime_error("Missing Script 32 MissionOver command.");
                auto script32Unlock = unlockedScript.record();
                if (script32Unlock.integer() != 3) throw std::runtime_error("Missing Script 32 unlock command.");
                route.script32UnlockedScript = script32Unlock.integer();
                script32Unlock.finish();
                auto script33 = scripts.script(route.script32UnlockedScript);
                const auto script33Count = script33.integer();
                if (script33Count < 8) throw std::runtime_error("Truncated Script 33.");
                auto script33Gate = script33.record();
                if (script33Gate.integer() != 64) throw std::runtime_error("Missing Script 33 checkpoint.");
                route.script33CheckpointWait = script33Gate.remainingBytes();
                route.script33Checkpoint = makeCheckpoint(readCheckpointCommand(script33Gate, 64).object);
                auto exit33 = script33.record(), fade33 = script33.record(), title33 = script33.record();
                if (exit33.integer() != 99 || readScriptObject(exit33) != "Player" ||
                    fade33.integer() != 42 || title33.integer() != 65)
                    throw std::runtime_error("Invalid Script 33 entrance.");
                route.script33EntranceFadeMs = readFadeCommand(fade33, 42, 0).durationMs;
                route.script33Title = missionTitle(title33.integer());
                title33.finish();
                previousCinematicShot.clear();
                nextMissionObjectiveId.reset();
                route.script33Intro.fades.push_back({0, 0, false});
                readCinematic(readCinematic, script33, script33Count - 4, 0, route.script33Intro,
                              script33Moves, script33Dialogue, script33Placements,
                              &script33Animations, &script33Motions, nullptr, 66);
                for (const auto& [time, duration, id, portrait] : script33Dialogue) {
                    if (!sheetString(id, 6))
                        throw std::runtime_error("Invalid retail Script 33 dialogue.");
                    route.script33Intro.dialogue.push_back({time, duration, {}, sheetString(id, 6), portrait});
                }
                const auto objective33 = [&](uint32_t id) -> std::string {
                    if (!sheetString(id, 6))
                        throw std::runtime_error("Invalid retail Script 33 objective.");
                    return sheetString(id, 6);
                };
                if (!nextMissionObjectiveId) throw std::runtime_error("Missing retail Script 33 entry objective.");
                route.script33EntryObjective = objective33(*nextMissionObjectiveId);
                auto entry33 = script33.record(), driveObjective33 = script33.record(), drive33 = script33.record();
                if (entry33.integer() != 89 || driveObjective33.integer() != 66 || drive33.integer() != 105)
                    throw std::runtime_error("Invalid Script 33 drive commands.");
                route.script33DriveCommands = {{89, entry33.remainingBytes()},
                    {66, driveObjective33.remainingBytes()}, {105, drive33.remainingBytes()}};
                route.script33DriveObjective = objective33(readMissionObjective(driveObjective33));
                const auto checkpoint33 = readCheckpointCommand(drive33, 105);
                if (readScriptObject(entry33) != "aLincoln_00" || checkpoint33.vehicle != "aLincoln_00")
                    throw std::runtime_error("Invalid Script 33 mission vehicle.");
                route.script33DriveCheckpoint = makeCheckpoint(checkpoint33.object);
                auto raceClearSeats = script33.record(), raceFade = script33.record();
                if (raceClearSeats.integer() != 99 || readScriptObject(raceClearSeats) != "aLincoln_00" ||
                    raceFade.integer() != 42)
                    throw std::runtime_error("Invalid Script 33 race entrance.");
                route.script33RaceFadeMs = readFadeCommand(raceFade, 42, 0).durationMs;
                previousCinematicShot.clear();
                route.script33RaceIntro.fades.push_back({0, 0, false});
                readCinematic(readCinematic, script33, script33Count, 0, route.script33RaceIntro,
                              script33RaceMoves, script33RaceDialogue, script33RacePlacements,
                              &script33RaceAnimations, nullptr, nullptr, 102);
                auto racer = script33.record(), raceStart = script33.record();
                if (racer.integer() != 103 || raceStart.integer() != 104)
                    throw std::runtime_error("Invalid Script 33 race setup.");
                raceStart.finish();
                route.script33Rival = racer.string();
                route.script33RivalSpeedKmh = racer.signedInteger();
                const auto rivalPathName = racer.string();
                racer.finish();
                const auto course = findObject(raceCourseName), rivalPath = findObject(rivalPathName);
                if (route.script33RivalSpeedKmh <= 0 || course.type != 14 || rivalPath.type != 14 ||
                    course.waypoints.size() < 2 || rivalPath.waypoints.size() < 2)
                    throw std::runtime_error("Invalid Script 33 race course or opponent path.");
                route.script33RaceMarker = makeCheckpoint("CheckpointRace_dummy");
                route.script33RaceCourse = course.waypoints;
                route.script33RivalPath = rivalPath.waypoints;
                auto finishRace = script33.record(), exitPlayer = script33.record(), clearRace = script33.record(),
                    exitRival = script33.record();
                if (finishRace.integer() != 96 || finishRace.integer() != 0 ||
                    exitPlayer.integer() != 99 || readScriptObject(exitPlayer) != "Player" ||
                    clearRace.integer() != 68 || exitRival.integer() != 99 ||
                    readScriptObject(exitRival) != route.script33Rival)
                    throw std::runtime_error("Invalid Script 33 post-race sequence.");
                finishRace.finish();
                clearRace.finish();
                previousCinematicShot.clear();
                readCinematic(readCinematic, script33, script33Count, 0, route.script33Closing,
                              script33ClosingMoves, script33ClosingDialogue, script33ClosingPlacements,
                              &script33ClosingAnimations, nullptr, nullptr, 3);
                for (const auto& [time, duration, id, portrait] : script33ClosingDialogue)
                    route.script33Closing.dialogue.push_back({time, duration, {}, objective33(id), portrait});
                if (!route.script33Closing.missionOverMs)
                    throw std::runtime_error("Missing Script 33 MissionOver command.");
                auto parallelUnlock = script33.record();
                if (parallelUnlock.integer() != 3) throw std::runtime_error("Missing Script 33 parallel unlock.");
                route.script33UnlockedScripts = {route.script33Closing.nextScript, parallelUnlock.integer()};
                parallelUnlock.finish();
                for (size_t index = 0; index < route.script33UnlockedScripts.size(); ++index) {
                    auto unlocked = scripts.script(route.script33UnlockedScripts[index]);
                    if (!unlocked.integer()) throw std::runtime_error("Empty Script 33 follow-up.");
                    auto gate = unlocked.record();
                    if (gate.integer() != 64) throw std::runtime_error("Missing Script 33 follow-up checkpoint.");
                    if (route.script33UnlockedScripts[index] == 36)
                        route.script36EntranceWait = gate.remainingBytes();
                    route.script33UnlockedCheckpoints[index] = makeCheckpoint(readCheckpointCommand(gate, 64).object);
                }
                auto script36 = scripts.script(route.script33UnlockedScripts[0]);
                const auto script36Count = script36.integer();
                if (script36Count < 8) throw std::runtime_error("Truncated Script 36.");
                script36.record(); // The opening checkpoint was resolved above.
                auto exit36 = script36.record(), fade36 = script36.record(), title36 = script36.record();
                if (exit36.integer() != 99 || readScriptObject(exit36) != "Player" ||
                    fade36.integer() != 42 || title36.integer() != 65)
                    throw std::runtime_error("Invalid Script 36 entrance.");
                route.script36EntranceFadeMs = readFadeCommand(fade36, 42, 0).durationMs;
                route.script36Title = missionTitle(title36.integer());
                title36.finish();
                const auto readChapterThreeCinematic = [&](CityMissionCinematic& scene, auto& moves36, auto& lines,
                                                           auto& placements, auto& tracks, auto& motions,
                                                           uint32_t stop = 66) {
                    previousCinematicShot.clear();
                    nextMissionObjectiveId.reset();
                    scene.fades.push_back({0, 0, false});
                    readCinematic(readCinematic, script36, script36Count - 4, 0, scene,
                                  moves36, lines, placements, &tracks, &motions, nullptr, stop);
                    for (const auto& [time, duration, id, portrait] : lines)
                        scene.dialogue.push_back({time, duration, {}, objective33(id), portrait});
                };
                readChapterThreeCinematic(route.script36Intro, script36Moves, script36Dialogue, script36Placements,
                                          script36Animations, script36Motions);
                if (!nextMissionObjectiveId) throw std::runtime_error("Missing Script 36 travel objective.");
                route.script36TravelObjective = objective33(*nextMissionObjectiveId);
                auto travel36 = script36.record(), exitTravel36 = script36.record(),
                    protectJuan36 = script36.record(), fadeTravel36 = script36.record();
                if (travel36.integer() != 64 || exitTravel36.integer() != 99 ||
                    readScriptObject(exitTravel36) != "Player" || protectJuan36.integer() != 69 ||
                    fadeTravel36.integer() != 42)
                    throw std::runtime_error("Invalid Script 36 travel handoff.");
                route.script36TravelWait = travel36.remainingBytes();
                route.script36TravelCheckpoint = makeCheckpoint(readCheckpointCommand(travel36, 64).object);
                auto protectionPayload36 = protectJuan36.remainingBytes();
                const auto protection36 = readMissionCondition(protectJuan36, 69);
                if (!protection36 || protection36->target != "Juan_00")
                    throw std::runtime_error("Invalid Script 36 ally protection.");
                route.script36ArrivalFadeMs = readFadeCommand(fadeTravel36, 42, 0).durationMs;
                readChapterThreeCinematic(route.script36Arrival, script36ArrivalMoves, script36ArrivalDialogue,
                                          script36ArrivalPlacements, script36ArrivalAnimations, script36ArrivalMotions);
                if (!nextMissionObjectiveId) throw std::runtime_error("Missing Script 36 fight objective.");
                route.script36FightObjective = objective33(*nextMissionObjectiveId);
                route.script36FightCommands.emplace_back(69, std::move(protectionPayload36));
                for (const auto opcode : {57u, 45u, 44u, 45u, 46u, 85u, 85u, 91u, 57u}) {
                    auto command = script36.record();
                    if (command.integer() != opcode) throw std::runtime_error("Invalid Script 36 fight sequence.");
                    auto payload = command.remainingBytes();
                    if (opcode == 44 || opcode == 45 || opcode == 85) {
                        const auto name = readScriptObject(command);
                        const auto& weapons = route.script36Arrival.npcWeapons;
                        if (!weapons.count(name) || weapons.at(name) != 0 ||
                            ((opcode == 44) != (name == "Juan_00")))
                            throw std::runtime_error("Invalid Script 36 unarmed fighter.");
                    } else if (opcode == 57) command.integer();
                    command.finish();
                    route.script36FightCommands.emplace_back(opcode, std::move(payload));
                }
                auto debriefExit = script36.record();
                if (debriefExit.integer() != 99 || readScriptObject(debriefExit) != "Player")
                    throw std::runtime_error("Missing Script 36 debrief exit.");
                readChapterThreeCinematic(route.script36Debrief, script36DebriefMoves, script36DebriefDialogue,
                                          script36DebriefPlacements, script36DebriefAnimations, script36DebriefMotions, 16);
                route.script36Debrief.fades.clear();
                auto pickupWait = script36.record(), juanRun = script36.record(), pickupObjective = script36.record();
                if (pickupWait.integer() != 57 || juanRun.integer() != 26 || pickupObjective.integer() != 66)
                    throw std::runtime_error("Missing Script 36 pickup handoff.");
                route.script36PickupCommands.emplace_back(57, pickupWait.remainingBytes());
                const auto runTime = route.script36Debrief.durationMs + pickupWait.integer();
                pickupWait.finish();
                auto runner = juanRun.string(), marker = juanRun.string();
                juanRun.finish();
                if (runner != "Juan_00") throw std::runtime_error("Unexpected Script 36 runner.");
                script36DebriefMotions.push_back({runTime, std::move(runner), std::move(marker), true, false});
                route.script36PickupObjective = objective33(readMissionObjective(pickupObjective));
                for (const auto opcode : {57u, 87u, 99u, 57u}) {
                    auto command = script36.record();
                    if (command.integer() != opcode) throw std::runtime_error("Invalid Script 36 pickup objective.");
                    auto payload = command.remainingBytes();
                    if (opcode == 57) command.integer();
                    else if (readScriptObject(command) != (opcode == 99 ? "Player" : "aPickup_00"))
                        throw std::runtime_error("Unexpected Script 36 pickup command target.");
                    command.finish();
                    route.script36PickupCommands.emplace_back(opcode, std::move(payload));
                }
                readChapterThreeCinematic(route.script36Reinforcements, script36ReinforcementMoves,
                                          script36ReinforcementDialogue, script36ReinforcementPlacements,
                                          script36ReinforcementAnimations, script36ReinforcementMotions);
                route.script36Reinforcements.fades.erase(route.script36Reinforcements.fades.begin());
                if (!nextMissionObjectiveId) throw std::runtime_error("Missing Script 36 second fight objective.");
                route.script36SecondFightObjective = objective33(*nextMissionObjectiveId);
                for (const auto opcode : {57u, 45u, 44u, 45u, 45u, 46u, 85u, 85u, 85u, 91u, 57u}) {
                    auto command = script36.record();
                    if (command.integer() != opcode)
                        throw std::runtime_error("Invalid Script 36 second fight sequence.");
                    auto payload = command.remainingBytes();
                    if (opcode == 44 || opcode == 45 || opcode == 85) {
                        const auto name = readScriptObject(command);
                        const bool unarmedActor = route.script36Arrival.npcWeapons.count(name) != 0;
                        const bool armedActor = route.script36Reinforcements.npcWeapons.count(name) != 0;
                        if ((!unarmedActor && !armedActor) || ((opcode == 44) != (name == "Juan_00")))
                            throw std::runtime_error("Unexpected Script 36 second fight actor.");
                    } else if (opcode == 57) command.integer();
                    command.finish();
                    route.script36SecondFightCommands.emplace_back(opcode, std::move(payload));
                }
                auto fade36Closing = script36.record();
                if (fade36Closing.integer() != 42) throw std::runtime_error("Missing Script 36 closing fade.");
                route.script36ClosingFadeMs = readFadeCommand(fade36Closing, 42, 0).durationMs;
                readChapterThreeCinematic(route.script36Closing, script36ClosingMoves, script36ClosingDialogue,
                                          script36ClosingPlacements, script36ClosingAnimations, script36ClosingMotions, 3);
                if (!route.script36Closing.missionOverMs)
                    throw std::runtime_error("Missing Script 36 MissionOver command.");
                route.script36UnlockedScript = route.script36Closing.nextScript;
                auto script37 = scripts.script(route.script36UnlockedScript);
                if (!script37.integer()) throw std::runtime_error("Truncated Script 37.");
                auto script37Gate = script37.record();
                if (script37Gate.integer() != 64) throw std::runtime_error("Missing Script 37 checkpoint.");
                route.script37Checkpoint = makeCheckpoint(readCheckpointCommand(script37Gate, 64).object);
            }
            opening.payphone->postFight = std::move(postFight);
            // WeaponManager::createWeapon maps unarmed weapon type 0 to metatype 50.
            const auto fists = city.weaponMetatypes.find(50);
            if (fists == city.weaponMetatypes.end() || fists->second.weaponType != 0 || fists->second.range <= 0)
                throw std::runtime_error("Missing retail Fists weapon range.");
            opening.payphone->handRangeCm = static_cast<float>(fists->second.range);
            opening.payphone->handDamage = fists->second.damage;
            opening.payphone->handConeDegrees = fists->second.cone; // OG-415: Weapon +0x44, punch's isTargetInRange
            // OG-422: the weapons an NPC's WeaponManager::createWeapon builds, and each gun model's
            // flash_dummy_gun-node (Weapon::loadWeaponFlash parents the muzzle flash to it).
            opening.payphone->weaponMetatypes = city.weaponMetatypes;
            for (const auto metatype : {8u, 41u, 0u, 128u, 155u, 42u, 123u, 130u, 11u}) {
                const auto weapon = city.weaponMetatypes.find(metatype);
                if (weapon == city.weaponMetatypes.end() || weapon->second.model.empty()) continue;
                CityPayphoneRoute::WeaponModel model;
                const auto gun = loadScene(assets, weapon->second.model, true, false);
                const auto dummy = std::find_if(gun.nodes.begin(), gun.nodes.end(),
                                                [](const CityNode& node) { return node.name == "flash_dummy_gun-node"; });
                if (dummy != gun.nodes.end()) model.flashDummy = *dummy;
                if (!weapon->second.muzzle.empty())
                    model.muzzleTimeline = loadScene(assets, weapon->second.muzzle, true, true).hasSceneAnimations;
                opening.payphone->weaponModels.emplace(metatype, std::move(model));
            }
            const auto resolvePlacements = [&](const auto& commands, auto& placements) {
                for (const auto& [timeMs, cue] : commands) {
                    // OG-179: ScriptManager::moveObject 0x33f0f9 returns at once for an object that
                    // is not enabled (LevelObject::isEnabled). The production player has no enable
                    // state: no resolved scene enables or disables the Player (every Player cue is
                    // a MoveTo), so its MoveTo always runs; a scene that does is unbound.
                    if (cue.actor == "Player" && cue.action != CityScriptActorAction::moveTo)
                        throw std::runtime_error("unbound: Enable/Disable(Player) in a cinematic (the Player's "
                                                 "LevelObject::isEnabled, read by ScriptManager::moveObject)");
                    CityCinematicPlacement placement{timeMs, cue.actor, {}, {},
                        cue.action != CityScriptActorAction::disable};
                    if (placement.visible) {
                        const auto marker = findObject(cue.marker);
                        if (marker.type == 3 && cue.action == CityScriptActorAction::moveTo) {
                            const auto target = std::find_if(placements.rbegin(), placements.rend(), [&](const auto& previous) {
                                return previous.actor == cue.marker && previous.visible;
                            });
                            placement.position = target == placements.rend() ? marker.position : target->position;
                            placement.rotationDegrees = target == placements.rend() ? marker.rotation : target->rotationDegrees;
                        } else if (marker.type != 10 && !((marker.type == 6 || marker.type == 13) &&
                                   cue.action == CityScriptActorAction::moveTo)) {
                            throw std::runtime_error("Invalid retail cinematic actor marker " + cue.marker);
                        } else {
                            placement.position = marker.position;
                            placement.rotationDegrees = marker.rotation;
                        }
                        // ScriptManager::moveObject: s_type 3 (a vehicle) seats the player; any other
                        // target is PlayerTest::teleportTo.
                        placement.playerTeleport = cue.actor == "Player" &&
                            cue.action == CityScriptActorAction::moveTo && marker.type != 3;
                        if (cue.actor == "Player" && cue.action == CityScriptActorAction::moveTo && marker.type == 3)
                            placement.seatVehicle = cue.marker;
                        if (marker.type != 3) {
                            placement.targetMaterial = marker.transformationTriangle[0];
                            placement.targetTriangle = marker.transformationTriangle[1];
                        }
                    }
                    placements.push_back(std::move(placement));
                }
            };
            resolvePlacements(payphonePlacements, opening.payphone->cinematicPlacements);
            resolvePlacements(postFightPlacements, opening.payphone->postFight.placements);
            if (auto& next = opening.payphone->postFight.nextCheckpoint) {
                resolvePlacements(nextMissionPlacements, next->cinematic.placements);
                resolvePlacements(pierPlacements, next->pierCinematic.placements);
                resolvePlacements(shopPlacements, next->weaponShopCinematic.placements);
                resolvePlacements(lcClosingPlacements, next->lcClosingCinematic.placements);
                resolvePlacements(postLcPlacements, next->postLcIntro.placements);
                resolvePlacements(postLcAmbushPlacements, next->postLcAmbush.placements);
                resolvePlacements(postLcConfrontationPlacements, next->postLcConfrontation.placements);
                resolvePlacements(postLcPhonePlacements, next->postLcPhone.placements);
                resolvePlacements(postLcFightIntroPlacements, next->postLcFightIntro.placements);
                resolvePlacements(locoNextPlacements, next->locoNextIntro.placements);
                resolvePlacements(locoCooperPlacements, next->locoCooperIntro.placements);
                resolvePlacements(cooperNextPlacements, next->cooperNextIntro.placements);
                resolvePlacements(cooperArrivalPlacements, next->cooperNextArrival.placements);
                resolvePlacements(cooperClosingPlacements, next->cooperNextClosing.placements);
                resolvePlacements(brawlNextPlacements, next->brawlNextIntro.placements);
                resolvePlacements(basketballPlacements, next->basketballArrival.placements);
                resolvePlacements(basketballClosingPlacements, next->basketballClosing.placements);
                resolvePlacements(postBasketballPlacements, next->postBasketballIntro.placements);
                resolvePlacements(postBasketballApproach, next->postBasketballApproach);
                resolvePlacements(postBasketballAmbushPlacements, next->postBasketballAmbush.placements);
                resolvePlacements(repairArrivalPlacements, next->repairArrival.placements);
                resolvePlacements(deliveryPlacements, next->deliveryClosing.placements);
                resolvePlacements(elToroPlacements, next->elToroIntro.placements);
                resolvePlacements(elToroArrivalPlacements, next->elToroArrival.placements);
                resolvePlacements(elToroInterludePlacements, next->elToroInterlude.placements);
                resolvePlacements(elToroDeparturePlacements, next->elToroDeparture.placements);
                resolvePlacements(elToroClosingPlacements, next->elToroClosing.placements);
                resolvePlacements(vanIntroPlacements, next->vanMissionIntro.placements);
                resolvePlacements(vanBriefingPlacements, next->vanBriefing.placements);
                resolvePlacements(vanArrivalPlacements, next->vanArrival.placements);
                resolvePlacements(vanReentryPlacements, next->vanReentryBriefing.placements);
                resolvePlacements(vanSecondArrivalPlacements, next->vanSecondArrival.placements);
                resolvePlacements(vanHandshakePlacements, next->vanHandshake.placements);
                resolvePlacements(vanHandshakeBriefingPlacements, next->vanHandshakeBriefing.placements);
                resolvePlacements(vanThirdArrivalPlacements, next->vanThirdArrival.placements);
                resolvePlacements(vanFourthArrivalPlacements, next->vanFourthArrival.placements);
                resolvePlacements(script19Placements, next->script19Intro.placements);
                resolvePlacements(script19ArrivalPlacements, next->script19Arrival.placements);
                resolvePlacements(script19ClosingPlacements, next->script19Closing.placements);
                resolvePlacements(script20Placements, next->script20Intro.placements);
                resolvePlacements(script20ArrivalPlacements, next->script20Arrival.placements);
                resolvePlacements(script20InterludePlacements, next->script20Interlude.placements);
                resolvePlacements(script20RetreatPlacements, next->script20Retreat.placements);
                resolvePlacements(script32Placements, next->script32Intro.placements);
                resolvePlacements(script33Placements, next->script33Intro.placements);
                resolvePlacements(script33RacePlacements, next->script33RaceIntro.placements);
                resolvePlacements(script33ClosingPlacements, next->script33Closing.placements);
                resolvePlacements(script36Placements, next->script36Intro.placements);
                resolvePlacements(script36ArrivalPlacements, next->script36Arrival.placements);
                resolvePlacements(script36ReinforcementPlacements, next->script36Reinforcements.placements);
                resolvePlacements(script36ClosingPlacements, next->script36Closing.placements);
                for (const auto name : {"Player", "Juan_00"}) {
                    const auto& placements = next->script36Arrival.placements;
                    const auto origin = std::find_if(placements.rbegin(), placements.rend(), [&](const auto& cue) {
                        return cue.actor == name && cue.visible;
                    });
                    if (origin == placements.rend()) throw std::runtime_error("Missing Script 36 debrief actor.");
                    auto& cue = next->script36Debrief.placements.emplace_back(*origin);
                    cue.timeMs = 0;
                }
                resolvePlacements(script36DebriefPlacements, next->script36Debrief.placements);
                resolvePlacements(script19SecondFightPlacements, next->script19SecondFightPlacements);
                resolvePlacements(script19ThirdFightPlacements, next->script19ThirdFightPlacements);
                resolvePlacements(vanPolicePlacements, next->vanPoliceReveal.placements);
            }
        }
    }
    const auto bindVehicle = [&](CityActor& placed, const PlacementObject& definition) {
        placed.radioStation = definition.radioStation;
        if (definition.vehicle) {
            bindCityVehicleRecord(placed, *definition.vehicle, libraries);
            // OG-425: LevelObject::GetMetatype 0x316a51 of the placed car (GetMetatypeFromName of its name).
            const auto metatype = city.metatypes.find(definition.vehicle->name);
            if (metatype >= 0) placed.vehicleMetatype = metatype;
        }
    };
    const CityVehicleDefinition* openingVehicle = nullptr;
    for (const auto& placement : placements) {
        const auto marker = findObject(placement.marker);
        // PlayerTest::switchContext uses char_pthug for the city context.
        const auto actor = placement.actor == "Player" ?
            PlacementObject{5, "./char_pthug.bdae", {}, {}, {1, 1, 1}} : findObject(placement.actor);
        if (marker.type != 10 || actor.model.empty())
            throw std::runtime_error("Invalid retail intro placement for " + placement.actor);
        opening.actors.push_back({placement.actor, loadScene(assets, actor.model, true, true),
            marker.position, marker.rotation, actor.scale, placement.startMs});
        auto& placed = opening.actors.back();
        bindVehicle(placed, actor);
        if (const auto disabled = disabledActors.find(placement.actor); disabled != disabledActors.end())
            opening.actors.back().endMs = disabled->second;
        if (placement.actor == vehicleName) {
            opening.vehicleActor = opening.actors.size() - 1;
            constexpr size_t waitStolenHighlight = 1; // LevelObject::showHighlight(1).
            auto highlights = loadCityHighlights(assets, libraries);
            if (waitStolenHighlight >= highlights.size())
                throw std::runtime_error("Missing retail WaitStolen highlight.");
            opening.vehicleObjective = std::move(highlights[waitStolenHighlight]);
            const auto findMount = [&](std::string_view name) -> std::optional<size_t> {
                const auto mount = std::find_if(placed.model.nodes.begin(), placed.model.nodes.end(),
                    [&](const CityNode& node) { return node.name == name; });
                if (mount == placed.model.nodes.end()) return std::nullopt;
                return static_cast<size_t>(mount - placed.model.nodes.begin());
            };
            const auto firstLight = findMount("dummy_light_01-node");
            const auto secondLight = findMount("dummy_light_02-node");
            if (firstLight && secondLight) {
                const auto loadLight = [&](const char* path) {
                    auto scene = loadCityScene(assets, path);
                    if (scene.particleEmitters.empty()) readParticleEmitters(BresReader(scene), scene, true);
                    // These meshes have UVs and an image entry separate from the diffuse effect.
                    if (scene.images.size() == 1 && scene.materials.size() == 1) {
                        auto& material = scene.materials.begin()->second;
                        if (material.texture.empty()) material.texture = scene.images.front();
                    }
                    return scene;
                };
                placed.lights = CityVehicleLights{{*firstLight, *secondLight},
                    {loadLight("car_light_00.bdae"), loadLight("car_light_01.bdae")}};
            }
            openingVehicle = actor.vehicle;
        }
    }
    if (opening.vehicleProtection && (!opening.vehicleActor ||
        opening.actors[*opening.vehicleActor].name != opening.vehicleProtection->target ||
        !opening.actors[*opening.vehicleActor].vehicleHealth))
        throw std::runtime_error("Missing opening mission vehicle " + opening.vehicleProtection->target);
    if (opening.vehicleProtection) {
        // GSFailure::draw2d's text 4 (RetailGSFailure::captionText, OG-458): 0x305a for a death, 0x305d for an
        // arrest, 0x304d for any other failure.
        if (const char* title = strings.getString(0x304d)) opening.vehicleProtection->failureTitle = title;
        if (const char* title = strings.getString(0x305a)) opening.vehicleProtection->deathTitle = title;
        if (const char* title = strings.getString(0x305d)) opening.vehicleProtection->arrestTitle = title;
        // The failure screen's input prompt is string ID 0x5001.
        if (const char* prompt = strings.getString(0x5001)) opening.vehicleProtection->failurePrompt = prompt;
    }
    if (!animations.empty() || !payphoneAnimations.empty()) {
        // OG-389: decoded at this first use, as before, by the load's one owner (shared with the spawn
        // actors / cars and the Character globals).
        const auto& library = *libraries.require(retailActorAnimationResource);
        for (const auto& command : animations) {
            const auto actor = std::find_if(opening.actors.begin(), opening.actors.end(),
                                            [&](const CityActor& entry) { return entry.name == command.actor; });
            if (actor == opening.actors.end())
                throw std::runtime_error("Missing retail animation actor " + command.actor);
            if (actor->animations.empty()) actor->skins = readActorSkins(actor->model);
            if (actor->skins.empty())
                throw std::runtime_error("Missing retail skin for " + command.actor);
            actor->animations.push_back({command.startMs, readClip(library, &actor->model, command.first),
                                          readClip(library, &actor->model, command.loop)});
        }
        const auto player = std::find_if(opening.actors.begin(), opening.actors.end(),
                                         [](const CityActor& actor) { return actor.name == "Player"; });
        const auto bindVehiclePlayer = [&](const CityVehicleDefinition& vehicle, const CityScene& playerModel,
                                           auto& seated, auto& characterClips) {
            bindCityVehiclePlayerClips(library, vehicle, playerModel, seated, characterClips);
        };
        if (openingVehicle && player != opening.actors.end())
            bindVehiclePlayer(*openingVehicle, player->model, opening.vehicleSeated, opening.vehicleCharacterClips);
        if (opening.followCameraMs && player != opening.actors.end()) {
            opening.walk = readClip(library, &player->model, "move_walk");
            // Original PlayerTest::move selects specific animation188 for full
            // movement; the supplied unarmed clip is move_run. Scripted walking
            // retains its separate move_walk clip and authored travel speed.
            opening.run = readClip(library, &player->model, "move_run");
            const auto rootSpeed = [](const CityAnimationClip& clip) {
                for (const auto& channel : clip.channels) {
                    if (channel.transform != CityAnimationTransform::translation || channel.target != "Bip01-node") continue;
                    // OG-379: the root at the clip's start and end (the whole track sampled there), not the
                    // first and last keys inside the clip.
                    const auto first = sampleRetailAnimationChannel(channel, 0);
                    const auto last = sampleRetailAnimationChannel(channel, int32_t(clip.durationMs));
                    const auto speed = std::hypot(last[0] - first[0], last[1] - first[1]) * 1000 / clip.durationMs;
                    if (std::isfinite(speed) && speed > 0) return speed;
                }
                throw std::runtime_error("Missing retail locomotion root motion for " + clip.name);
            };
            opening.walkSpeed = rootSpeed(opening.walk);
            opening.runSpeed = rootSpeed(opening.run);
        }
        if (opening.payphone) {
            auto& route = *opening.payphone;
            if (payphoneWalk) {
                const auto& [start, actor, markerName] = *payphoneWalk;
                const auto marker = findObject(markerName);
                const auto from = std::find_if(route.cinematicPlacements.rbegin(), route.cinematicPlacements.rend(),
                    [&](const auto& cue) { return cue.timeMs <= start && cue.actor == actor && cue.visible; });
                if (marker.type != 10 || from == route.cinematicPlacements.rend() || opening.walkSpeed <= 0)
                    throw std::runtime_error("Invalid retail payphone walk.");
                // OG-420: script 17 79 ActorWalkTo(Juan_00, Marker_C2M0_J03), held by 80 WaitForStop(Juan_00):
                // the walk, and so the wait, ends inside the 100 cm arrival radius (arriveCityCinematicWalk).
                route.walk = CityCinematicWalk{start, 0, actor, from->position, marker.position};
                route.walk->destinations = {marker.position};
                route.walk->speedCmPerMs = opening.walkSpeed / 1000;
                route.walk->targetRotationDegrees = marker.rotation; // OG-556: moveObject's reads when skipped
                route.walk->targetMaterial = marker.transformationTriangle[0];
                route.walk->targetTriangle = marker.transformationTriangle[1];
                route.walk->targetTransformation = true;
                arriveCityCinematicWalk(*route.walk, false);
                const auto delay = route.walk->durationMs;
                if (delay > UINT32_MAX - route.cinematicDurationMs)
                    throw std::runtime_error("Retail payphone walk timeline overflow.");
                route.cinematicDurationMs += delay;
                const auto shift = [&](uint32_t& time) { if (time > start) time += delay; };
                for (auto& cue : route.cinematicPlacements) shift(cue.timeMs);
                for (auto& cue : route.cinematicFades) shift(cue.startMs);
                for (auto& cue : route.cinematicAudio) shift(cue.timeMs);
                for (auto& cue : route.cinematicDialogue) shift(cue.startMs);
                for (auto& cue : payphoneMoves) shift(cue.startMs);
                for (auto& cue : payphoneAnimations) {
                    if (cue.startMs == start && cue.actor == actor) cue.startMs += delay;
                    else shift(cue.startMs);
                }
            }
            if (player != opening.actors.end()) {
                player->combatClips = cityMeleeClips(library, player->model); // OG-415: punched reactions
                player->handPunches = std::array{
                    readClip(library, &player->model, "combat_hand_rightpunch"),
                    readClip(library, &player->model, "combat_hand_leftpunch")};
                for (const auto& command : payphoneAnimations) {
                    if (command.actor != player->name) continue;
                    opening.payphone->playerAnimations.push_back({
                        command.startMs, readClip(library, &player->model, command.first),
                        readClip(library, &player->model, command.loop)});
                }
            }
            for (const auto& cue : opening.payphone->cinematicPlacements) {
                if (!cue.visible || cue.actor == "Player" ||
                    std::any_of(opening.actors.begin(), opening.actors.end(), [&](const CityActor& actor) {
                        return actor.payphoneOnly && actor.name == cue.actor;
                    })) continue;
                const auto definition = findObject(cue.actor);
                if (definition.model.empty()) throw std::runtime_error("Missing retail payphone actor " + cue.actor);
                opening.actors.push_back({cue.actor, loadScene(assets, definition.model, true, true),
                    cue.position, cue.rotationDegrees, definition.scale, 0});
                auto& actor = opening.actors.back();
                actor.payphoneOnly = true;
                if (cue.actor == "Loco_00") {
                    // OG-415: the payphone attacker's record words and melee clips.
                    actor.npcRecord = definition.npcRecord;
                    if (!actor.npcRecord) throw std::runtime_error("Missing retail payphone attacker NPC record.");
                    actor.npcMetatype = city.metatypes.find(actor.name); // OG-487: LevelObject::GetMetatype
                    actor.combatClips = cityMeleeClips(library, actor.model);
                    actor.pursuitWalk = readClip(library, &actor.model, "move_walk");
                    actor.handPunches = std::array{
                        readClip(library, &actor.model, "combat_hand_rightpunch"),
                        readClip(library, &actor.model, "combat_hand_leftpunch")};
                    actor.defeatAnimation = CityActorAnimation{0,
                        readClip(library, &actor.model, "move_idle_to_dead"),
                        readClip(library, &actor.model, "move_dead_idle")};
                }
                actor.skins = readActorSkins(actor.model);
                if (actor.skins.empty()) throw std::runtime_error("Missing retail payphone skin for " + cue.actor);
                for (const auto& command : payphoneAnimations) {
                    if (command.actor != cue.actor) continue;
                    actor.animations.push_back({command.startMs, readClip(library, &actor.model, command.first),
                                               readClip(library, &actor.model, command.loop)});
                }
                if (actor.animations.empty() || actor.animations.front().startMs > cue.timeMs) {
                    const auto idle = readClip(library, &actor.model, "move_idle");
                    actor.animations.insert(actor.animations.begin(), {cue.timeMs, idle, idle});
                }
                if (route.walk && route.walk->actor == actor.name) {
                    const auto walk = readClip(library, &actor.model, "move_walk");
                    const auto next = std::lower_bound(actor.animations.begin(), actor.animations.end(),
                        route.walk->startMs, [](const auto& animation, auto time) { return animation.startMs < time; });
                    actor.animations.insert(next, {route.walk->startMs, walk, walk});
                }
            }
            const auto findCinematicActor = [&](std::string_view name) {
                return std::find_if(opening.actors.begin(), opening.actors.end(), [&](const CityActor& entry) {
                    return entry.name == name && (entry.name == "Player" || entry.payphoneOnly);
                });
            };
            if (route.postFight.nextCheckpoint) {
                auto& next = *route.postFight.nextCheckpoint;
                const auto retailVehicle = findObject(next.targetVehicle).vehicle;
                const auto playerActor = findCinematicActor("Player");
                if (!retailVehicle || playerActor == opening.actors.end())
                    throw std::runtime_error("Missing next mission vehicle or player model.");
                bindVehiclePlayer(*retailVehicle, playerActor->model, next.vehicleSeated, next.vehicleCharacterClips);
                const auto loadCinematicActor = [&](const CityCinematicPlacement& cue) {
                    if (!cue.visible || findCinematicActor(cue.actor) != opening.actors.end()) return;
                    const auto definition = findObject(cue.actor);
                    if (definition.model.empty())
                        throw std::runtime_error("Missing retail cinematic model " + cue.actor);
                    opening.actors.push_back({cue.actor, loadScene(assets, definition.model, true, true),
                        cue.position, cue.rotationDegrees, definition.scale, 0});
                    auto& actor = opening.actors.back();
                    actor.payphoneOnly = true;
                    actor.npcHealth = definition.npcHealth;
                    actor.npcFaction = definition.npcFaction; // OG-181
                    bindVehicle(actor, definition);
                    if (!definition.vehicle) {
                        actor.skins = readActorSkins(actor.model);
                        if (actor.skins.empty())
                            throw std::runtime_error("Missing retail cinematic skin " + cue.actor);
                    }
                };
                const auto loadCinematicActors = [&](const CityMissionCinematic& scene) {
                    for (const auto& cue : scene.placements) loadCinematicActor(cue);
                };
                loadCinematicActors(next.cinematic);
                loadCinematicActors(next.pierCinematic);
                loadCinematicActors(next.weaponShopCinematic);
                loadCinematicActors(next.lcClosingCinematic);
                loadCinematicActors(next.postLcIntro);
                loadCinematicActors(next.postLcAmbush);
                loadCinematicActors(next.postLcConfrontation);
                loadCinematicActors(next.postLcPhone);
                loadCinematicActors(next.postLcFightIntro);
                loadCinematicActors(next.locoNextIntro);
                loadCinematicActors(next.locoCooperIntro);
                loadCinematicActors(next.cooperNextIntro);
                loadCinematicActors(next.cooperNextArrival);
                loadCinematicActors(next.cooperNextClosing);
                loadCinematicActors(next.brawlNextIntro);
                loadCinematicActors(next.postBasketballIntro);
                loadCinematicActors(next.postBasketballAmbush);
                loadCinematicActors(next.deliveryClosing);
                loadCinematicActors(next.elToroIntro);
                loadCinematicActors(next.elToroArrival);
                loadCinematicActors(next.elToroInterlude);
                loadCinematicActors(next.elToroDeparture);
                loadCinematicActors(next.elToroClosing);
                loadCinematicActors(next.vanMissionIntro);
                loadCinematicActors(next.vanArrival);
                loadCinematicActors(next.vanSecondArrival);
                loadCinematicActors(next.vanHandshake);
                loadCinematicActors(next.vanThirdArrival);
                loadCinematicActors(next.vanFourthArrival);
                loadCinematicActors(next.script19Intro);
                loadCinematicActors(next.script19Arrival);
                loadCinematicActors(next.script19Closing);
                loadCinematicActors(next.script20Intro);
                loadCinematicActors(next.script20Arrival);
                loadCinematicActors(next.script32Intro);
                loadCinematicActors(next.script33Intro);
                loadCinematicActors(next.script33RaceIntro);
                loadCinematicActors(next.script36Intro);
                loadCinematicActors(next.script36Arrival);
                loadCinematicActors(next.script36Reinforcements);
                loadCinematicActors(next.vanPoliceReveal);
                loadCinematicActors(next.basketballArrival);
                const auto prepareFightActor = [&](std::string_view name) {
                    const auto actor = findCinematicActor(name);
                    if (actor == opening.actors.end()) throw std::runtime_error("Missing retail fight actor.");
                    const auto fightDefinition = findObject(actor->name);
                    actor->npcHealth = fightDefinition.npcHealth;
                    actor->npcFaction = fightDefinition.npcFaction; // OG-181
                    if (!actor->npcHealth || *actor->npcHealth <= 0)
                        throw std::runtime_error("Invalid retail fight actor health.");
                    actor->fightIdle = readClip(library, &actor->model, "move_idle");
                    if (!actor->pursuitWalk) actor->pursuitWalk = readClip(library, &actor->model, "move_walk");
                    if (!actor->handPunches) actor->handPunches = std::array{
                        readClip(library, &actor->model, "combat_hand_rightpunch"),
                        readClip(library, &actor->model, "combat_hand_leftpunch")};
                    if (!actor->defeatAnimation) actor->defeatAnimation = CityActorAnimation{0,
                        readClip(library, &actor->model, "move_idle_to_dead"),
                        readClip(library, &actor->model, "move_dead_idle")};
                    // OG-415: the melee AI's record words and clips.
                    actor->npcRecord = fightDefinition.npcRecord;
                    if (!actor->npcRecord) throw std::runtime_error("Missing retail fight actor NPC record.");
                    actor->npcMetatype = city.metatypes.find(actor->name); // OG-487: LevelObject::GetMetatype
                    if (actor->combatClips.empty()) actor->combatClips = cityMeleeClips(library, actor->model);
                };
                for (const auto& [opcode, payload] : next.postLcFightCommands) {
                    if (opcode != 29) continue;
                    const auto attack = decodeCityActorAttack({opcode, payload});
                    if (attack.target != "Player") throw std::runtime_error("Invalid retail Loco attack target.");
                    prepareFightActor(attack.attacker);
                }
                for (const auto& target : next.cooperFightTargets) prepareFightActor(target);
                // OG-438: opcode 46 0x33ac02 (script 27 75) walks GameObjectManager list 0 and sends every enabled NPC
                // of faction 1 or 2 into the fight, not only the kill targets: the NPCs the C2M501 arrival enabled (21)
                // and did not disable again by its end (LC_00 at 39, Juan_00 at 41; their Disable 87 / 91 come after
                // the fight).
                next.cooperFightAllies.clear();
                for (const auto& cue : next.cooperNextArrival.placements) {
                    const auto& name = cue.actor;
                    if (name == "Player" ||
                        std::find(next.cooperFightTargets.begin(), next.cooperFightTargets.end(), name) !=
                            next.cooperFightTargets.end() ||
                        std::find(next.cooperFightAllies.begin(), next.cooperFightAllies.end(), name) !=
                            next.cooperFightAllies.end())
                        continue;
                    const auto last = std::find_if(next.cooperNextArrival.placements.rbegin(),
                        next.cooperNextArrival.placements.rend(), [&](const auto& entry) { return entry.actor == name; });
                    if (!last->visible) continue;
                    const auto definition = findObject(name);
                    if (definition.type != 5 || !definition.npcFaction ||
                        (*definition.npcFaction != 1 && *definition.npcFaction != 2))
                        continue;
                    loadCinematicActor(*last);
                    prepareFightActor(name);
                    next.cooperFightAllies.push_back(name);
                }
                for (const auto& target : next.basketballFightTargets) prepareFightActor(target);
                for (const auto& target : next.postBasketballAmbushTargets) prepareFightActor(target);
                for (const auto& target : next.elToroSecondFightTargets) prepareFightActor(target);
                for (const auto* placements : {&next.script19SecondFightPlacements, &next.script19ThirdFightPlacements})
                    for (const auto& cue : *placements) {
                        loadCinematicActor(cue);
                        const auto actor = findCinematicActor(cue.actor);
                        if (actor != opening.actors.end() && !actor->fightIdle) prepareFightActor(cue.actor);
                    }
                for (const auto& cue : next.postBasketballApproach) {
                    loadCinematicActor(cue);
                    if (cue.actor != next.postBasketballVehicle) prepareFightActor(cue.actor);
                }
                for (const auto& name : {"Juan_00", "YakuzaB_00", "Loco_00", "Loco_01"})
                    prepareFightActor(name);
                for (const auto& [opcode, payload] : next.vanProtectionCommands) {
                    if (opcode != 29) continue;
                    const auto attack = decodeCityActorAttack({opcode, payload});
                    auto actor = findCinematicActor(attack.attacker);
                    const auto definition = findObject(attack.attacker);
                    // WeaponManager::createWeapon maps the retail pistol type 1 to metatype 8.
                    const auto weapon = city.weaponMetatypes.find(8);
                    if (actor == opening.actors.end() || definition.npcWeaponType != 1 ||
                        weapon == city.weaponMetatypes.end() || weapon->second.weaponType != 1 ||
                        weapon->second.damage <= 0 || weapon->second.range <= 0 || weapon->second.shootFrequency <= 0)
                        throw std::runtime_error("Missing retail script 31 attacker weapon.");
                    actor->scriptedRangedWeapon = weapon->second;
                    actor->scriptedAim = readClip(library, &actor->model, "combat_gun_1handed_idle");
                }
                for (const auto& [name, type] : next.script20Arrival.npcWeapons) {
                    prepareFightActor(name);
                    const auto actor = findCinematicActor(name);
                    const auto pistol = city.weaponMetatypes.find(8);
                    if (type != 1 || pistol == city.weaponMetatypes.end() || pistol->second.weaponType != type ||
                        pistol->second.damage <= 0 || pistol->second.range <= 0 || pistol->second.shootFrequency <= 0)
                        throw std::runtime_error("Missing retail Script 20 pistol definition.");
                    actor->scriptedRangedWeapon = pistol->second;
                    if (!actor->scriptedAim) actor->scriptedAim = readClip(library, &actor->model, "combat_gun_1handed_idle");
                }
                for (const auto& [name, type] : next.script36Arrival.npcWeapons)
                    prepareFightActor(name);
                for (const auto& [name, type] : next.script36Reinforcements.npcWeapons) {
                    prepareFightActor(name);
                    const auto actor = findCinematicActor(name);
                    // WeaponManager::createWeapon maps the retail shotgun type 2 to metatype 41.
                    const auto shotgun = city.weaponMetatypes.find(41);
                    if (type != 2 || shotgun == city.weaponMetatypes.end() || shotgun->second.weaponType != type ||
                        shotgun->second.damage <= 0 || shotgun->second.range <= 0 || shotgun->second.shootFrequency <= 0)
                        throw std::runtime_error("Missing Script 36 shotgun definition.");
                    actor->scriptedRangedWeapon = shotgun->second;
                    actor->scriptedAim = readClip(library, &actor->model, "combat_gun_2handed_idle");
                }
                const auto cooper = findObject("aCooper_00").vehicle;
                if (!cooper) throw std::runtime_error("Missing retail Cooper vehicle definition.");
                const auto postBasketballVehicle = findObject(next.postBasketballVehicle).vehicle;
                const auto approachPlayer = findCinematicActor("Player");
                if (!postBasketballVehicle || approachPlayer == opening.actors.end())
                    throw std::runtime_error("Missing retail script 29 vehicle or player model.");
                bindVehiclePlayer(*cooper, approachPlayer->model, next.elToroCooperSeated, next.elToroCooperClips);
                const auto van = findObject("aVan_00").vehicle;
                if (!van) throw std::runtime_error("Missing retail van vehicle definition.");
                bindVehiclePlayer(*van, approachPlayer->model, next.vanVehicleSeated, next.vanVehicleClips);
                const auto lincoln = findObject("aLincoln_00").vehicle;
                if (!lincoln) throw std::runtime_error("Missing retail Lincoln vehicle definition.");
                bindVehiclePlayer(*lincoln, approachPlayer->model, next.lincolnSeated, next.lincolnClips);
                const auto pickup = findObject("aPickup_00").vehicle;
                if (!pickup) throw std::runtime_error("Missing retail pickup definition.");
                bindVehiclePlayer(*pickup, approachPlayer->model, next.pickupSeated, next.pickupClips);
                bindVehiclePlayer(*postBasketballVehicle, approachPlayer->model,
                                  next.postBasketballVehicleSeated, next.postBasketballVehicleClips);
                if (next.locoGuardPlacement) {
                    loadCinematicActor(*next.locoGuardPlacement);
                    prepareFightActor(next.locoGuardPlacement->actor);
                }
            }
            const auto bindCinematic = [&](CityMissionCinematic& scene, const auto& commands) {
                for (const auto& command : commands) {
                    const auto actor = findCinematicActor(command.actor);
                    if (actor == opening.actors.end()) {
                        if (std::any_of(scene.placements.begin(), scene.placements.end(),
                            [&](const auto& cue) { return cue.actor == command.actor && cue.visible; }))
                            throw std::runtime_error("Missing retail cinematic actor " + command.actor);
                        continue;
                    }
                    scene.actorAnimations[command.actor].push_back({
                        command.startMs, readClip(library, &actor->model, command.first),
                        readClip(library, &actor->model, command.loop)});
                }
            };
            bindCinematic(route.postFight, postFightAnimations);
            if (auto& next = route.postFight.nextCheckpoint) {
                bindCinematic(next->cinematic, nextMissionAnimations);
                bindCinematic(next->pierCinematic, pierAnimations);
                bindCinematic(next->lcClosingCinematic, lcClosingAnimations);
                bindCinematic(next->postLcIntro, postLcAnimations);
                bindCinematic(next->postLcAmbush, postLcAmbushAnimations);
                bindCinematic(next->postLcConfrontation, postLcConfrontationAnimations);
                bindCinematic(next->postLcPhone, postLcPhoneAnimations);
                bindCinematic(next->postLcFightIntro, postLcFightIntroAnimations);
                bindCinematic(next->locoNextIntro, locoNextAnimations);
                bindCinematic(next->cooperNextIntro, cooperNextAnimations);
                bindCinematic(next->cooperNextArrival, cooperArrivalAnimations);
                bindCinematic(next->cooperNextClosing, cooperClosingAnimations);
                bindCinematic(next->brawlNextIntro, brawlNextAnimations);
                bindCinematic(next->postBasketballIntro, postBasketballAnimations);
                bindCinematic(next->postBasketballAmbush, postBasketballAmbushAnimations);
                bindCinematic(next->deliveryClosing, deliveryAnimations);
                bindCinematic(next->elToroIntro, elToroAnimations);
                bindCinematic(next->elToroArrival, elToroArrivalAnimations);
                bindCinematic(next->elToroInterlude, elToroInterludeAnimations);
                bindCinematic(next->elToroDeparture, elToroDepartureAnimations);
                bindCinematic(next->elToroClosing, elToroClosingAnimations);
                bindCinematic(next->vanMissionIntro, vanIntroAnimations);
                bindCinematic(next->vanArrival, vanArrivalAnimations);
                bindCinematic(next->vanSecondArrival, vanSecondArrivalAnimations);
                bindCinematic(next->vanHandshake, vanHandshakeAnimations);
                bindCinematic(next->vanFourthArrival, vanFourthArrivalAnimations);
                bindCinematic(next->script19Intro, script19Animations);
                bindCinematic(next->script19Arrival, script19ArrivalAnimations);
                bindCinematic(next->script19Closing, script19ClosingAnimations);
                bindCinematic(next->script20Intro, script20Animations);
                bindCinematic(next->script20Arrival, script20ArrivalAnimations);
                bindCinematic(next->script20Interlude, script20InterludeAnimations);
                bindCinematic(next->script20Retreat, script20RetreatAnimations);
                bindCinematic(next->script32Intro, script32Animations);
                bindCinematic(next->script33Intro, script33Animations);
                bindCinematic(next->script33RaceIntro, script33RaceAnimations);
                bindCinematic(next->script33Closing, script33ClosingAnimations);
                bindCinematic(next->script36Intro, script36Animations);
                bindCinematic(next->script36Arrival, script36ArrivalAnimations);
                bindCinematic(next->script36Debrief, script36DebriefAnimations);
                bindCinematic(next->script36Reinforcements, script36ReinforcementAnimations);
                bindCinematic(next->script36Closing, script36ClosingAnimations);
                bindCinematic(next->vanPoliceReveal, vanPoliceAnimations);
                const auto bindInitialIdle = [&](CityMissionCinematic& scene) {
                    for (const auto& cue : scene.placements) {
                        if (!cue.visible) continue;
                        const auto actor = findCinematicActor(cue.actor);
                        if (actor == opening.actors.end() || actor->vehicleHealth) continue;
                        auto& track = scene.actorAnimations[cue.actor];
                        if (!track.empty() && track.front().startMs <= cue.timeMs) continue;
                        auto idle = readClip(library, &actor->model, "move_idle");
                        track.insert(track.begin(), {cue.timeMs, idle, idle});
                    }
                };
                bindInitialIdle(next->postLcPhone);
                bindInitialIdle(next->postLcConfrontation);
                bindInitialIdle(next->postLcFightIntro);
                bindInitialIdle(next->locoNextIntro);
                bindInitialIdle(next->cooperNextIntro);
                bindInitialIdle(next->cooperNextArrival);
                bindInitialIdle(next->cooperNextClosing);
                bindInitialIdle(next->brawlNextIntro);
                bindInitialIdle(next->postBasketballIntro);
                bindInitialIdle(next->postBasketballAmbush);
                bindInitialIdle(next->deliveryClosing);
                bindInitialIdle(next->elToroIntro);
                bindInitialIdle(next->elToroArrival);
                bindInitialIdle(next->elToroInterlude);
                bindInitialIdle(next->elToroDeparture);
                bindInitialIdle(next->elToroClosing);
                bindInitialIdle(next->vanMissionIntro);
                bindInitialIdle(next->vanArrival);
                bindInitialIdle(next->vanSecondArrival);
                bindInitialIdle(next->vanHandshake);
                bindInitialIdle(next->vanThirdArrival);
                bindInitialIdle(next->vanFourthArrival);
                bindInitialIdle(next->script19Intro);
                bindInitialIdle(next->script19Arrival);
                bindInitialIdle(next->script19Closing);
                bindInitialIdle(next->script20Intro);
                bindInitialIdle(next->script20Arrival);
                bindInitialIdle(next->script20Retreat);
                bindInitialIdle(next->script32Intro);
                bindInitialIdle(next->script33Intro);
                bindInitialIdle(next->script33Closing);
                bindInitialIdle(next->script36Intro);
                bindInitialIdle(next->script36Arrival);
                bindInitialIdle(next->script36Reinforcements);
                bindInitialIdle(next->script36Closing);
                bindInitialIdle(next->vanPoliceReveal);
                bindInitialIdle(next->basketballArrival);
                for (const auto& cue : next->weaponShopCinematic.placements) {
                    if (!cue.visible || cue.actor == next->targetVehicle) continue;
                    const auto actor = findCinematicActor(cue.actor);
                    if (actor == opening.actors.end())
                        throw std::runtime_error("Missing retail weapon shop actor " + cue.actor);
                    auto idle = readClip(library, &actor->model, "move_idle");
                    next->weaponShopCinematic.actorAnimations[cue.actor].push_back({cue.timeMs, idle, idle});
                }
                const auto bindMotions = [&](CityMissionCinematic& scene, const std::vector<MotionCommand>& commands) {
                    for (const auto& motion : commands) {
                        const auto actor = findCinematicActor(motion.actor);
                        const auto target = std::find_if(scene.placements.begin(), scene.placements.end(),
                            [&](const auto& cue) {
                                return &scene == &next->script36Debrief && cue.actor == motion.marker && cue.visible;
                            });
                        const auto destination = target == scene.placements.end() ? findObject(motion.marker) :
                            PlacementObject{10, {}, target->position};
                        const auto origin = std::find_if(scene.placements.rbegin(), scene.placements.rend(),
                            [&](const auto& placement) {
                                return placement.timeMs <= motion.time && placement.actor == motion.actor && placement.visible;
                            });
                        if (actor == opening.actors.end() ||
                            (motion.followsPath ? destination.type != 14 : destination.type != 10 && destination.type != 6) ||
                            origin == scene.placements.rend())
                            throw std::runtime_error("Invalid retail cinematic movement for " + motion.actor);
                        auto clip = readClip(library, &actor->model, motion.running ? "move_run" : "move_walk");
                        const auto root = std::find_if(clip.channels.begin(), clip.channels.end(), [](const auto& channel) {
                            return channel.transform == CityAnimationTransform::translation && channel.target == "Bip01-node";
                        });
                        if (root == clip.channels.end())
                            throw std::runtime_error("Missing retail locomotion root track.");
                        // OG-379: the root at the clip's start and end (whole track), not the first and
                        // last keys inside the clip.
                        const auto first = sampleRetailAnimationChannel(*root, 0);
                        const auto last = sampleRetailAnimationChannel(*root, int32_t(clip.durationMs));
                        const auto stride = std::hypot(last[0] - first[0], last[1] - first[1]);
                        if (stride <= 0) throw std::runtime_error("Invalid retail locomotion stride.");
                        auto waypoints = destination.waypoints;
                        const auto endpoint = motion.followsPath ? waypoints.back() : destination.position;
                        auto start = origin->position;
                        if (&scene == &next->postLcTail) {
                            const auto prior = std::find_if(scene.motions.rbegin(), scene.motions.rend(),
                                [&](const auto& cue) { return cue.travel.actor == motion.actor; });
                            if (prior != scene.motions.rend()) start = prior->travel.to;
                        }
                        if ((&scene == &next->elToroArrival || &scene == &next->vanHandshake ||
                             &scene == &next->vanFourthArrival || &scene == &next->script20Interlude ||
                             &scene == &next->script20Retreat || &scene == &next->script32Intro ||
                             &scene == &next->script36Debrief) &&
                            !motion.followsPath) {
                            const auto prior = std::find_if(scene.motions.rbegin(), scene.motions.rend(),
                                [&](const auto& cue) {
                                    return cue.travel.actor == motion.actor && cue.travel.startMs >= origin->timeMs;
                                });
                            if (prior != scene.motions.rend()) {
                                const auto& travel = prior->travel;
                                const float t = travel.durationMs ?
                                    std::min(1.f, float(motion.time - travel.startMs) / travel.durationMs) : 1.f;
                                for (size_t axis = 0; axis < start.size(); ++axis)
                                    start[axis] = travel.from[axis] + (travel.to[axis] - travel.from[axis]) * t;
                            }
                        }
                        // OG-420: the walk ends inside the 100 cm arrival radius of its marker (or its path's
                        // last waypoint, leaving each earlier waypoint at the radius), not on it; the duration
                        // and the end pose both follow (arriveCityCinematicWalk).
                        CityCinematicWalk travel{motion.time, 0, motion.actor, start, endpoint, {},
                                                 target == scene.placements.end() ? std::string{} : target->actor};
                        travel.destinations = motion.followsPath ? std::move(waypoints) :
                            std::vector<std::array<float, 3>>{endpoint};
                        travel.speedCmPerMs = stride / clip.durationMs;
                        // OG-556: moveObject's reads of the target for a skipped 25 / 26 (an actor target: its placement).
                        travel.followsPath = motion.followsPath;
                        travel.targetTransformation = target == scene.placements.end();
                        travel.targetRotationDegrees = travel.targetTransformation ? destination.rotation :
                            target->rotationDegrees;
                        if (travel.targetTransformation) {
                            travel.targetMaterial = destination.transformationTriangle[0];
                            travel.targetTriangle = destination.transformationTriangle[1];
                        }
                        arriveCityCinematicWalk(travel, motion.followsPath);
                        scene.motions.push_back({std::move(travel), std::move(clip)});
                    }
                };
                bindMotions(next->pierCinematic, pierMotions);
                bindMotions(next->weaponShopCinematic, shopMotions);
                bindMotions(next->lcClosingCinematic, lcClosingMotions);
                bindMotions(next->postLcIntro, postLcMotions);
                bindMotions(next->postLcAmbush, postLcAmbushMotions);
                for (const auto& [opcode, payload] : next->postLcTailConditions) {
                    const auto condition = decodeCityMissionCondition({opcode, payload});
                    if (!condition || std::any_of(next->postLcTail.placements.begin(), next->postLcTail.placements.end(),
                            [&](const auto& cue) { return cue.actor == condition->target; })) continue;
                    const auto origin = std::find_if(next->postLcAmbush.placements.rbegin(), next->postLcAmbush.placements.rend(),
                        [&](const auto& cue) { return cue.actor == condition->target; });
                    const auto actor = findCinematicActor(condition->target);
                    if (origin == next->postLcAmbush.placements.rend() || !origin->visible || actor == opening.actors.end())
                        throw std::runtime_error("Missing retail tailing actor " + condition->target);
                    auto& placement = next->postLcTail.placements.emplace_back(*origin);
                    placement.timeMs = 0;
                    auto idle = readClip(library, &actor->model, "move_idle");
                    next->postLcTail.actorAnimations[condition->target].push_back({0, idle, idle});
                }
                bindMotions(next->postLcTail, postLcTailMotions);
                bindCityPathWaits(next->postLcTail); // OG-409: script 25 107 / 108 WaitPathEnded
                bindMotions(next->postLcConfrontation, postLcConfrontationMotions);
                bindMotions(next->cooperNextArrival, cooperArrivalMotions);
                bindMotions(next->postBasketballAmbush, postBasketballAmbushMotions);
                bindMotions(next->elToroArrival, elToroArrivalMotions);
                bindMotions(next->elToroDeparture, elToroDepartureMotions);
                bindMotions(next->elToroClosing, elToroClosingMotions);
                bindMotions(next->vanArrival, vanArrivalMotions);
                bindMotions(next->vanSecondArrival, vanSecondArrivalMotions);
                bindMotions(next->vanHandshake, vanHandshakeMotions);
                bindMotions(next->vanFourthArrival, vanFourthArrivalMotions);
                bindMotions(next->script19Arrival, script19ArrivalMotions);
                bindMotions(next->script20Arrival, script20ArrivalMotions);
                for (const auto& cue : next->script20Arrival.placements) {
                    if (!cue.visible || !next->script20Arrival.npcWeapons.count(cue.actor) ||
                        next->script20Interlude.npcWeapons.count(cue.actor)) continue;
                    auto origin = cue;
                    origin.timeMs = 0;
                    const auto& motions = next->script20Arrival.motions;
                    const auto motion = std::find_if(motions.rbegin(), motions.rend(),
                        [&](const auto& item) { return item.travel.actor == cue.actor; });
                    if (motion != motions.rend()) origin.position = motion->travel.to;
                    next->script20Interlude.placements.insert(next->script20Interlude.placements.begin(), std::move(origin));
                }
                bindInitialIdle(next->script20Interlude);
                bindMotions(next->script20Interlude, script20InterludeMotions);
                bindMotions(next->script20Retreat, script20RetreatMotions);
                bindMotions(next->script32Intro, script32Motions);
                bindMotions(next->script33Intro, script33Motions);
                bindMotions(next->script36Intro, script36Motions);
                bindMotions(next->script36Arrival, script36ArrivalMotions);
                bindMotions(next->script36Debrief, script36DebriefMotions);
                bindMotions(next->script36Reinforcements, script36ReinforcementMotions);
                bindMotions(next->script36Closing, script36ClosingMotions);
                bindMotions(next->script19Closing, script19ClosingMotions);
                for (const auto& approach : vanProtectionMotions) {
                    const auto& arrival = next->vanSecondArrival;
                    const auto origin = std::find_if(arrival.placements.rbegin(), arrival.placements.rend(),
                        [&](const auto& cue) { return cue.actor == approach.actor; });
                    if (origin == arrival.placements.rend() || !origin->visible)
                        throw std::runtime_error("Missing retail van protection approach origin.");
                    auto placement = *origin;
                    for (const auto& motion : arrival.motions)
                        if (motion.travel.actor == approach.actor) placement.position = motion.travel.to;
                    placement.timeMs = 0;
                    next->vanProtectionApproach.placements.push_back(std::move(placement));
                }
                bindMotions(next->vanProtectionApproach, vanProtectionMotions);
            }
        }
    }

    std::map<std::string, CityCamera> shots;
    for (size_t i = 0; i < city.districts.size(); ++i) {
        const auto& district = city.districts[i];
        CityDataReader map(district.objectsPath, district.objects);
        const auto count = map.integer();
        for (uint32_t j = 0; j < count; ++j) {
            auto record = map.record();
            if (record.integer() != 7) continue;  // SceneCamera
            const auto name = record.string();
            if (!names.count(name)) continue;
            CityCamera shot{};
            record.skip(16);  // GameObjectBasic flags, list, and highlight fields.
            record.string();  // sceneName
            record.string();  // nodeName
            record.skip(4);   // poolSize
            for (auto& coordinate : shot.eye) coordinate = record.signedInteger();
            record.skip(25);  // Rotation, scale, and the SceneCamera boolean.
            shot.farPlane = record.signedInteger() / 65536.f;
            shot.fovDegrees = record.signedInteger() / 65536.f;
            shot.nearPlane = record.signedInteger() / 65536.f;
            for (auto& coordinate : shot.target) coordinate = record.signedInteger();
            if (shot.nearPlane <= 0 || shot.farPlane <= shot.nearPlane ||
                shot.fovDegrees <= 0 || shot.fovDegrees >= 180)
                throw std::runtime_error("Invalid retail opening camera projection.");
            const auto inserted = shots.emplace(name, shot).second;
            if (inserted && !moves.empty() && name == moves.front().first) opening.district = i;
            if (shots.size() == names.size()) {
                if (opening.followCameraMs) {
                    // GS3DStuff::load uses one named heightmap for the world.
                    opening.heightMap = loadScene(assets, "santa_monica_heightmap.bdae");
                    if (opening.heightMap.meshes.size() != 1)
                        throw std::runtime_error("Expected one retail world navigation heightmap mesh.");
                    opening.navigation = loadNavigation(assets, opening.heightMap.meshes.front());
                }
                for (const auto& move : moves)
                    opening.cameras.push_back({shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                if (opening.payphone) {
                    for (const auto& move : payphoneMoves)
                        opening.payphone->cinematicCameras.push_back(
                            {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                    for (const auto& move : postFightMoves)
                        opening.payphone->postFight.cameras.push_back(
                            {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                    if (auto& next = opening.payphone->postFight.nextCheckpoint) {
                        for (const auto& move : nextMissionMoves)
                            next->cinematic.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : pierMoves)
                            next->pierCinematic.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : shopMoves)
                            next->weaponShopCinematic.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : lcClosingMoves)
                            next->lcClosingCinematic.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : postLcMoves)
                            next->postLcIntro.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : postLcAmbushMoves)
                            next->postLcAmbush.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : postLcConfrontationMoves)
                            next->postLcConfrontation.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : postLcPhoneMoves)
                            next->postLcPhone.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : postLcFightIntroMoves)
                            next->postLcFightIntro.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : locoNextMoves)
                            next->locoNextIntro.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : locoCooperMoves)
                            next->locoCooperIntro.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : cooperNextMoves)
                            next->cooperNextIntro.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : cooperArrivalMoves)
                            next->cooperNextArrival.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : cooperClosingMoves)
                            next->cooperNextClosing.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : brawlNextMoves)
                            next->brawlNextIntro.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : basketballMoves)
                            next->basketballArrival.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : postBasketballMoves)
                            next->postBasketballIntro.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : postBasketballAmbushMoves)
                            next->postBasketballAmbush.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : repairArrivalMoves)
                            next->repairArrival.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : deliveryMoves)
                            next->deliveryClosing.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : elToroMoves)
                            next->elToroIntro.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : elToroArrivalMoves)
                            next->elToroArrival.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : elToroInterludeMoves)
                            next->elToroInterlude.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : elToroDepartureMoves)
                            next->elToroDeparture.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : elToroClosingMoves)
                            next->elToroClosing.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : vanIntroMoves)
                            next->vanMissionIntro.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : vanBriefingMoves)
                            next->vanBriefing.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : vanArrivalMoves)
                            next->vanArrival.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : vanReentryMoves)
                            next->vanReentryBriefing.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : vanSecondArrivalMoves)
                            next->vanSecondArrival.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : vanHandshakeMoves)
                            next->vanHandshake.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : vanHandshakeBriefingMoves)
                            next->vanHandshakeBriefing.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : vanThirdArrivalMoves)
                            next->vanThirdArrival.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : script20Moves)
                            next->script20Intro.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : script19ClosingMoves)
                            next->script19Closing.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : script36Moves)
                            next->script36Intro.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : script36ClosingMoves)
                            next->script36Closing.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : script36ReinforcementMoves)
                            next->script36Reinforcements.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : script36ArrivalMoves)
                            next->script36Arrival.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : script33ClosingMoves)
                            next->script33Closing.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : script33RaceMoves)
                            next->script33RaceIntro.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : script33Moves)
                            next->script33Intro.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : script32Moves)
                            next->script32Intro.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : script20RetreatMoves)
                            next->script20Retreat.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : script20InterludeMoves)
                            next->script20Interlude.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : script20ArrivalMoves)
                            next->script20Arrival.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : script19ArrivalMoves)
                            next->script19Arrival.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : script19Moves)
                            next->script19Intro.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : vanFourthArrivalMoves)
                            next->vanFourthArrival.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : vanPoliceMoves)
                            next->vanPoliceReveal.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        for (const auto& move : basketballClosingMoves)
                            next->basketballClosing.cameras.push_back(
                                {shots.at(move.first), shots.at(move.second), move.startMs, move.durationMs});
                        // OG-413: script 27 46 WaitForStop(LC_00), after 40 ActorWalkTo(LC_00, Marker_C2M5LC01).
                        bindCityStopWaits(next->cooperNextArrival);
                        // OG-416: every other route scene's WaitForStop (MISSIONS.md OG-416 has the table).
                        // Script 29 49 WaitForStop(Loco_00) after 44 ActorRunTo(Loco_00).
                        bindCityStopWaits(next->postBasketballAmbush);
                        // Script 30 48 WaitForStop(Loco_01) after 46 ActorWalkTo(Loco_01).
                        bindCityStopWaits(next->elToroArrival);
                        // Script 31 129 (YakuzaB_00, after 122 ActorRunTo), 131 and 139 (Juan_00, after 130 / 138
                        // ActorWalkTo); 142 ActorEnterCar(Player, aVan_00) (vanHandshakeEntryMs) follows them.
                        bindCityStopWaits(next->vanHandshake, {&next->vanHandshakeEntryMs});
                        // Script 31 222 WaitForStop(Latisha_00) after 207 ActorWalkTo(Latisha_00).
                        bindCityStopWaits(next->vanFourthArrival);
                        // Script 32 18 WaitForStop(Latisha_00) after 17 ActorWalkTo(Latisha_00).
                        bindCityStopWaits(next->script32Intro);
                        // Script 33 48 WaitForStop(Player) after 42 ActorWalkTo(Player).
                        bindCityStopWaits(next->script33Intro);
                        // Script 36 86 and 126 WaitForStop(YakuzaA_00) after 80 ActorWalkTo / 125 ActorRunTo.
                        bindCityStopWaits(next->script36Arrival);
                    }
                }
                opening.namedCameras = std::move(shots);
                return std::move(opening);
            }
        }
    }
    for (const auto& name : names)
        if (!shots.count(name)) throw std::runtime_error("Missing retail scene camera " + name);
    throw std::runtime_error("No retail scene cameras to resolve.");
}

std::optional<const std::vector<uint8_t>*> cityRouteScriptEntranceWait(const CityPostFightScene::MissionCheckpoint& route,
                                                                        uint32_t script)
{
    // Each entry is the UnlockScript id a route closing carries and the WaitCheckpoint the unlocked script opens
    // with (loadCityAssets reads both from the script table). An entry whose wait was not read never matches.
    const auto match = [&](std::optional<uint32_t> unlocked, const std::vector<uint8_t>& wait) {
        return unlocked && *unlocked == script && !wait.empty();
    };
    const std::pair<std::optional<uint32_t>, const std::vector<uint8_t>*> entrances[] = {
        {route.lcUnlockedScript, &route.postLcCheckpointWait},              // script 18's closing: script 25
        {route.locoUnlockedScript, &route.locoNextCheckpointWait},          // script 25: script 26
        {route.cooperUnlockedScript, &route.cooperNextCheckpointWait},      // script 26: script 27
        {route.brawlUnlockedScript, &route.brawlNextCheckpointWait},        // script 27: script 28
        {route.basketballUnlockedScript, &route.postBasketballCheckpointWait}, // script 28: script 29
        {route.deliveryUnlockedScripts.empty() ? std::nullopt
                                               : std::optional<uint32_t>(route.deliveryUnlockedScripts.front()),
         &route.elToroCheckpointWait},                                      // script 29: script 30
        {route.elToroUnlockedScript, &route.vanEntranceWait},               // script 30: script 31
        {route.vanUnlockedScript, &route.vanUnlockedWait},                  // script 31: script 19
        {route.script19UnlockedScript, &route.script19UnlockedWait},        // script 19: script 20
        {route.script20UnlockedScript, &route.script32CheckpointWait},      // script 20: script 32 (command 1)
        {route.script32UnlockedScript, &route.script33CheckpointWait},      // script 32: script 33
        {route.script33UnlockedScripts[0], &route.script36EntranceWait},    // script 33: script 36
    };
    for (const auto& [unlocked, wait] : entrances)
        if (match(unlocked, *wait)) return wait;
    // Script 33's parallel UnlockScript(43) and script 36's UnlockScript(37): CityRender runs neither script.
    if (route.script33UnlockedCheckpoints[1] && script == route.script33UnlockedScripts[1])
        return static_cast<const std::vector<uint8_t>*>(nullptr);
    if (route.script37Checkpoint && script == route.script36UnlockedScript)
        return static_cast<const std::vector<uint8_t>*>(nullptr);
    return std::nullopt;
}
