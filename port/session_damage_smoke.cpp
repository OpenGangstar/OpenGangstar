#include "session_damage_smoke.h"

#include "session_street.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <optional>
#include <vector>

namespace {
// One frame's draws of one car, against the rules of the original.
struct CarFrame {
    std::vector<SessionFrameRenderer::ActorDraw> body, interior, wheels, smoke, fire;
    size_t lastSolid = 0, firstTransparent = SIZE_MAX;
};

bool under(const RetailActorSceneNode* node, const RetailActorSceneNode* top)
{
    for (; node; node = node->parent())
        if (node == top) return top != nullptr;
    return false;
}

int channel(float value) { return int(value * 255 + .5f); }
}

void runSessionCarDamageSmoke(const SessionInputSmoke& game, SessionFrameRenderer& frames)
{
    SessionStreet street(game, "Car damage smoke");
    street.untilPlayable();
    auto& boundary = game.session.boundary();

    // A car of the street's own traffic with nothing named about it, the nearest one.
    RetailVehicle* car = nullptr;
    float nearest = 0;
    const auto start = street.player().getPosition();
    for (int waited = 0; !car; ++waited) {
        if (waited > 600) street.fail("no car came by");
        for (int list = 0; list < 3; ++list)
            for (auto* entry = street.lists().first(list); entry; entry = entry->next()) {
                auto* const each = dynamic_cast<RetailVehicle*>(entry);
                if (!each || !each->enabled() || !each->sceneNode() || !each->body() || each->isDead() || each->name() ||
                    !(each->flags() & 4u) || !each->pooledScene().repairMaterial || !each->pooledScene().repairLight)
                    continue;
                const auto p = each->getPosition();
                const float away = std::hypot(p[0] - start[0], p[1] - start[1]);
                if (!car || away < nearest) car = each, nearest = away;
            }
        if (!car) street.run(1);
    }
    const auto& nodes = car->pooledScene();
    auto& material = *nodes.repairMaterial->materialOwner(0);
    const int fullHealth = car->getMaxHealth();
    if (car->getHealth() != fullHealth) street.fail("the car is damaged already");

    std::vector<SessionFrameRenderer::ActorDraw> draws;
    std::vector<uint32_t> sorted; // the texture words of the actor entries, as drawAll 0x2d87a9 sorted them
    auto& scenes = boundary.sceneManager();
    const auto observed = scenes.sortObserver;
    size_t sorts = 0;
    scenes.sortObserver = [&](const RetailSceneSortRecord& record) {
        if (observed) observed(record);
        std::optional<RetailBatchMaterial> before;
        for (const auto k : record.order) {
            const auto& entry = record.entries[k];
            if (!entry.after) continue;
            if (!record.transparent) {
                auto material = *entry.after;
                // SDefaultNodeEntry::operator< 0x29f205: no entry's material is less than the one's before it.
                if (before && retailBatchMaterialLess(material, *before)) street.fail("the solid draws are not sorted");
                before = material;
            }
            if (entry.actor) sorted.push_back(entry.after->texture[0]);
        }
        ++sorts;
    };
    frames.actorDrawn = [&](const SessionFrameRenderer::ActorDraw& draw) { draws.push_back(draw); };
    struct Restore {
        std::function<void()> undo;
        ~Restore() { undo(); }
    } restore{[&] { frames.actorDrawn = {}; scenes.sortObserver = observed; }};

    const auto textureName = [&](uint32_t word) -> std::string {
        if (!word) return {};
        const auto& stream = game.session.batchStream()->textures;
        const size_t index = (word - 0x0A000000u) / 0x40u;
        const auto& name = index < stream.size() ? stream[index]
                                                 : boundary.cityTextureExtensionNames().at(index - stream.size());
        return name.rfind("./", 0) == 0 ? name.substr(2) : name;
    };

    // The stages in the order they must be seen, with the number of frames checked in each.
    enum Stage { intact, damaged, burning, exploding, wreck, fading, stages };
    const char* const names[] = {"intact", "damaged", "burning", "exploding", "wreck", "fading"};
    std::array<int, stages> seen{};
    int stage = intact, burningTime = 0, wreckTime = 0, fadeTime = 0, sortedFrames = 0, frame = 0, lastAlpha = 255, unseen = 0;
    bool smokeSeen = false, fireSeen = false;

    const auto step = [&] {
        draws.clear();
        sorted.clear();
        const int healthBefore = car->getHealth();
        street.run(1);
        ++frame;
        if (!car->enabled() || (car->flags() & 0x800u)) return; // gone, or taken away with the next update
        const auto& state = car->state();
        const int health = car->getHealth();
        const auto fail = [&](const std::string& what) {
            street.fail("frame " + std::to_string(frame) + " (" + names[stage] + ", health " + std::to_string(health) + "): " + what);
        };
        // The stage by the rules of Vehicle::Update 0x313b01, from the health and the times alone where they decide it.
        // Update ran after the shot or before it, so a frame in which the health changed may still show the stage before.
        const bool settled = health == healthBefore;
        const int now = state.explosionFinished ? (state.fadeTimer > 0 ? fading : wreck)
                        : state.exploding       ? exploding
                        : health <= 0           ? burning
                        : float(health) / float(fullHealth) < 0.3 ? damaged : intact;
        if (now < stage) fail(std::string("the stage went back to ") + names[now]);
        if (now == exploding && stage < exploding && (burningTime < 4900 || burningTime > 5100)) // 0x1387 = 4999 ms
            fail("it exploded after " + std::to_string(burningTime) + " ms");
        // The fade timer starts at -5000 (VEHICLE.md "The wreck of a car that was never repaired").
        if (now == wreck && state.fadeTimer != wreckTime - 5000)
            fail("the fade timer is " + std::to_string(state.fadeTimer) + " after " + std::to_string(wreckTime) + " ms");
        if (now == fading && stage != fading && (stage != wreck || wreckTime < 5000 || wreckTime > 5033))
            fail("the wreck lay for " + std::to_string(wreckTime) + " ms");
        stage = now;
        if (stage == burning) burningTime += 33;
        if (stage == wreck) wreckTime += 33;
        if (stage == fading) fadeTime += 33;
        if (!settled) return;

        CarFrame shown;
        for (size_t i = 0; i < draws.size(); ++i) {
            const auto& draw = draws[i];
            auto* const list = under(draw.node, &nodes.repairGlass->root())   ? &shown.smoke
                               : under(draw.node, &nodes.repairLight->root()) ? &shown.fire
                               : !under(draw.node, &car->sceneNode()->root()) ? nullptr
                               : draw.node == nodes.skin                      ? &shown.body
                               : under(draw.node, nodes.interior)             ? &shown.interior
                                                                              : &shown.wheels;
            if (cityMaterialTransparent(draw.mode)) shown.firstTransparent = std::min(shown.firstTransparent, i);
            else shown.lastSolid = std::max(shown.lastSolid, i);
            if (list) list->push_back(draw);
        }
        unseen = shown.body.empty() ? unseen + 1 : 0;
        if (unseen) return; // the camera looks away
        // What was sorted is what is drawn: SMaterial +8 is both operator<'s word and the material renderer's texture.
        // A particle system without a living particle is sorted and draws nothing.
        std::vector<std::string> wanted, got;
        for (const auto& draw : draws) got.push_back(draw.texture);
        for (const auto word : sorted) {
            const auto name = textureName(word);
            const bool drawn = wanted.size() < got.size() && got[wanted.size()] == name;
            if (drawn || (name != "smoke.tga" && name != "fire.tga")) wanted.push_back(name);
        }
        if (wanted != got) {
            std::string both;
            for (const auto& name : wanted) both += ' ' + name;
            both += "; drawn:";
            for (const auto& name : got) both += ' ' + name;
            fail("the drawn textures are not the sorted ones; sorted:" + both);
        }
        ++sortedFrames;

        const bool burned = stage >= exploding;
        const std::string skin = stage >= damaged ? "car_texture_damage.tga" : "car_texture.tga";
        int alpha = 255;
        if (stage == fading) alpha = std::clamp(int(255.f + -255.f * (float(state.fadeTimer) / 3000.f)), 0, 255);
        if (alpha > lastAlpha) fail("the wreck's alpha rises");
        lastAlpha = alpha;
        const auto painted = [&](const std::vector<SessionFrameRenderer::ActorDraw>& list, const std::string& texture, const char* what) {
            // GL reads SColor byte 0 as red: explode stores the bytes 25, 25, 35, 255 (0x3130d4..0x3130e4).
            const std::array<int, 4> color = burned ? std::array<int, 4>{25, 25, 35, alpha} : std::array<int, 4>{255, 255, 255, alpha};
            for (const auto& draw : list) {
                const auto& f = draw.fragment;
                const std::array<int, 4> is{channel(f.tintAndCutoff[0]), channel(f.tintAndCutoff[1]), channel(f.tintAndCutoff[2]),
                                            channel(f.diffuseAlpha)};
                if (draw.texture != texture) fail(std::string("the ") + what + " is drawn with " + draw.texture + ", not " + texture);
                if (is != color)
                    fail(std::string("the ") + what + "'s colour is " + std::to_string(is[0]) + ", " + std::to_string(is[1]) + ", " +
                         std::to_string(is[2]) + ", " + std::to_string(is[3]));
                if (uint32_t(draw.mode) != (stage == fading ? 25u : 0u))
                    fail(std::string("the ") + what + "'s material type is " + std::to_string(uint32_t(draw.mode)));
            }
        };
        if (shown.body.size() != 1 || !shown.body[0].skin) fail("the body is not one skin draw");
        painted(shown.body, skin, "body");
        painted(shown.interior, "car_interior.tga", "interior");
        // prepareMaterial 0x2a2cb1 takes a material of the scene's own library by its name, so wheels with the body's
        // material change with it.
        for (const auto& wheel : shown.wheels)
            painted({wheel}, wheel.node->materialOwner(0).get() == &material ? skin : "car_texture.tga", "wheel");
        if (((material.state().flags & 2u) != 0) == burned) fail("the body's lighting flag");
        // toggleInterior(true) and hideWheels: the explosion opens the car, postExplosion 0x30a2ad takes the wheels away.
        if (shown.interior.empty() == burned) fail(burned ? "no interior is drawn" : "an interior is drawn");
        if (stage >= wreck && !shown.wheels.empty()) fail("the wreck has wheels");
        if (stage == intact && !(shown.smoke.empty() && shown.fire.empty())) fail("an intact car smokes");
        if (stage < burning && !shown.fire.empty()) fail("a car that is not dead burns");
        // grabSceneNode 0x310499: types 25 and 13; the fade gives the fire 25 too.
        for (const auto& draw : shown.smoke)
            if (draw.texture != "smoke.tga" || uint32_t(draw.mode) != 25u || !draw.particles) fail("the smoke's material");
        for (const auto& draw : shown.fire)
            if (draw.texture != "fire.tga" || uint32_t(draw.mode) != (stage == fading ? 25u : 13u) || !draw.particles)
                fail("the fire's material");
        if (shown.firstTransparent < shown.lastSolid) fail("a transparent draw comes before a solid one");
        smokeSeen |= stage == damaged && !shown.smoke.empty();
        fireSeen |= stage == burning && !shown.fire.empty();
        ++seen[size_t(stage)];
    };

    const auto place = [&](float away = 500, int side = 0) {
        const auto p = car->getPosition(), right = car->getRight();
        const float cosine = side % 2 ? 0.f : side ? -1.f : 1.f, sine = side % 2 ? float(2 - side) : 0.f; // quarter turns
        street.player().setPosition({p[0] + away * (cosine * right[0] - sine * right[1]),
                                     p[1] + away * (sine * right[0] + cosine * right[1]), p[2]});
        street.face(p);
    };
    place();
    street.run(20);
    street.equip(3);
    place();
    for (int i = 0; i < 30; ++i) step();
    // The attack control, held; the player stays near the car and turned to it, as a player with the stick does.
    street.key('F', true);
    for (int i = 0; car->getHealth() > 0; ++i) {
        if (i > 600) street.fail("the shots do not destroy the car");
        const auto p = car->getPosition(), at = street.player().getPosition();
        if (std::hypot(p[0] - at[0], p[1] - at[1]) > 900) place();
        else street.face(p);
        step();
        // Some frames without a shot between two hits, long enough for the smoke to come.
        if (seen[damaged] && !smokeSeen) {
            street.key('F', false);
            for (int k = 0; k < 60 && !smokeSeen; ++k) step();
            street.key('F', true);
        }
    }
    street.key('F', false);
    // The explosion hurts within 700 (applyExplosionDamage 0x31325a). A place without a view of the car is left for the next.
    int side = 0;
    place(900, side);
    for (int i = 0; car->enabled() && !(car->flags() & 0x800u); ++i) {
        if (i > 900) street.fail("the wreck does not go away");
        step();
        if (unseen > 20) {
            side = (side + 1) % 4;
            place(900, side);
            unseen = 0;
        }
    }
    std::string counts;
    for (int i = 0; i < stages; ++i) {
        if (!seen[size_t(i)]) street.fail(std::string("the car was never drawn ") + names[i]);
        counts += (i ? ", " : "") + std::string(names[i]) + ' ' + std::to_string(seen[size_t(i)]);
    }
    if (!smokeSeen || !fireSeen) street.fail("no smoke or no fire was drawn");
    if (fadeTime < 2950 || fadeTime > 3033) street.fail("the wreck faded in " + std::to_string(fadeTime) + " ms");
    street.say("the car's frames by stage: " + counts + "; it burned " + std::to_string(burningTime) + " ms, lay as a wreck for " + std::to_string(wreckTime) +
               " ms and faded in " + std::to_string(fadeTime) + " ms; " +
               std::to_string(sortedFrames) + " frames drew their actors' textures as sorted (" + std::to_string(sorts) + " sorts)");
}
